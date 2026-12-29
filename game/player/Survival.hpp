#pragma once
// Real survival (D-P10, plan docs/ideas/ueberleben.md): health, death and waking up, clothing, campfires. The weather
// at the body is measured by world/BodyClimate (D-W44); this turns it into harm and gives back what protects against
// it (clothing, the heat of a fire). Pure rules and state here; the game side is game/player/SurvivalGame.cpp.
// Everything is an ECS component on the player entity (D28) or on the fire's own entity. Rules: assets/survival.json.
#include "Items.hpp"

#include <array>
#include <string>
#include <vector>

namespace game::player {

using namespace vox;

struct SurvivalRules {
    float health = 100.0f;
    float regen = 0.3f, regenBelow = 0.25f;  // HP/s while cold and heat stay below regenBelow
    float harmFrom = 0.5f, harmAtOne = 1.7f; // cold/hot from which it harms; HP/s at 1
    float breath = 40.0f, breathBack = 8.0f, drown = 10.0f; // s under water; s regained per s; HP/s without air
    float fallSafe = 9.0f, fallPerMs = 11.0f; // m/s of landing without harm; HP per m/s above that
    float lava = 50.0f;                       // HP/s with the feet in lava
    float avalanche = 14.0f, avalancheMost = 85.0f; // HP/s in the middle of flowing snow, HP one avalanche takes at most (D-W50)
    float slow = 0.45f, tire = 0.6f;          // walking speed and stamina x (1 - k * max(cold, hot))
    float shakeFrom = 0.3f, shake = 0.5f;     // shivering from which the hands shake; slower digging at full shivering
    float deathFade = 2.5f, wakeFade = 1.6f;  // s
    struct Fire {
        std::string wood = "block_holz";     // item burnt
        int build = 40, feed = 10;           // wood to build one, to feed it
        float burnPerWood = 15.0f, maxBurn = 1800.0f; // s
        float heatNear = 25.0f, near = 1.5f, heatFar = 5.0f, far = 4.0f, range = 6.0f, maxHeat = 45.0f; // °C at m
        float rainOut = 40.0f, snowShare = 0.3f; // s in heavy rain until it goes out; snow counts less
        float dry = 120.0f;                  // s for a soaked fire place to dry
        std::string ember = "magma_rock", ash = "charcoal";
        float emberRadius = 0.15f;           // m
        std::string model = "campfire";
        std::vector<std::string> flames{"campfire_flame_a", "campfire_flame_b"};
    } fire;
    std::vector<std::string> startKit; // given at the start (items.json ids)
    std::vector<std::string> supplies; // in the chest at the start
    void load(const nlohmann::json& j);
};

enum class Harm : int { None, Cold, Heat, Drowning, Fall, Lava, Avalanche, Tree, Other };
const char* deathText(Harm h); // German: "Du bist erfroren." ...

struct Vitals {
    float health = -1.0f, breath = -1.0f; // < 0: not set yet = full
    Harm lastHarm = Harm::None;
    float hurt = 0.0f;                    // 1 .. 0 after taking harm (red edge)
    int coldWarned = 0, hotWarned = 0;    // warning level shown (0..3)
    bool breathWarned = false;
    double lastVy = 0.0;                  // m/s after the last physics step
    bool wasOnGround = true;
    // Dying and waking up: 1 fading out, 2 moved, waiting for the world, 3 fading in.
    int phase = 0;
    float t = 0.0f;
    Harm cause = Harm::None;
    bool hasWake = false;                 // a fire to wake up at
    dvec3 wakeAt{0};                      // level-0 voxels
    float wakeYaw = 0.0f;
    bool hasBelongings = false;           // where the things lie
    dvec3 belongings{0};
    bool dying() const { return phase != 0; }
};

struct VitalsInput {
    float dt = 0.0f;
    float cold = 0.0f, hot = 0.0f;  // BodyClimate
    bool headUnderWater = false;
    bool inLava = false;
    float tree = 0.0f;              // HP by a falling tree or limb (D-W59)
    float avalanche = 0.0f;         // HP by flowing snow in this frame (D-W50)
    float impact = 0.0f;            // m/s of landing in this frame (0 = none)
};
// Returns true when the body died in this frame (health reached 0). Fills `warn` with a message on a new warning level.
bool updateVitals(Vitals& v, const SurvivalRules& r, const VitalsInput& in, std::string& warn);
float walkFactor(const SurvivalRules& r, float cold, float hot);
float staminaFactor(const SurvivalRules& r, float cold, float hot);
float handFactor(const SurvivalRules& r, float shivering); // digging speed

// Clothing worn, one item per slot (items.json "wear").
enum WearSlot : int { WEAR_HEAD, WEAR_BODY, WEAR_HANDS, WEAR_FEET, WEAR_COUNT };
int wearSlot(const std::string& name); // -1 unknown
const char* wearSlotName(int slot);    // German
struct Clothing {
    std::array<std::string, WEAR_COUNT> worn;
};
struct ClothingEffect {
    float clo = 0.0f, waterproof = 0.0f;
};
ClothingEffect clothingEffect(const Clothing& c, const ItemLibrary& items);

// A campfire: world voxels for the embers (they light the surroundings), the logs and flames as voxel instances.
struct Campfire {
    float fuel = 0.0f;  // s left
    bool lit = false;
    float wet = 0.0f;   // 0..1: soaked by rain; at 1 it goes out
    float open = 1.0f;  // share of the sky above it (probed now and then)
    float probe = 0.0f; // s until the next probe
    float yaw = 0.0f;
    dvec3 ember{0};     // center of the embers (level-0 voxels)
    u32 id = 0;
};
enum class FireEvent { None, BurntOut, RainedOut };
FireEvent updateFire(Campfire& f, const SurvivalRules::Fire& r, float dt, float rain, float snow);
float fireHeat(const SurvivalRules::Fire& r, float meters); // °C the fire adds at that distance (radiant)

} // namespace game::player
