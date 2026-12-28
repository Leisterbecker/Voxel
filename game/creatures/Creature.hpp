#pragma once
// ECS components of creatures (EnTT, D7). Positions in level-0 voxels like Transform; physics through
// CharacterBody + Locomotion where a creature walks on the ground inside the physics radius, otherwise the
// creature systems move it kinematically (flight, hops, climbing, far away).
#include "CreatureModels.hpp"

#include <entt/entt.hpp>

#include <array>

namespace game::creatures {

constexpr int MAX_ACTIONS = 12;

struct Creature {
    u16 species = 0;
    u16 model = 0;      // index into the species' baked models
    int coat = -1;          // model index of the winter coat worn now, -1: the normal (summer) model
    u8 sexIndex = 0;
    Age age = Age::Adult;
    bool young = false;  // not grown up (baby or juvenile)
    bool male = false;
    u64 seed = 0;       // individual randomness
    u64 group = 0;      // spawn group key (herd, family, pond colony)
    dvec3 home{0};      // level-0 voxels
    bool caught = false; // taken by a predator this frame: skipped, destroyed at the end of the update
};

// A school of fish (D-C25): the creature is the school, its Transform the center; the fish are light members that keep
// a slot in the school's shape, are drawn as instances and can be caught one by one.
struct SchoolFish {
    dvec3 pos{0};      // level-0 voxels
    vec3 vel{0};       // m/s
    vec3 slot{0};      // place in the school (m, school space: x right, y up, z back)
    float yaw = 0, pitch = 0, phase = 0, size = 1;
    // Flower visitors (D-C27): what the member is doing, where it is going, how long it stays, flowers since the nest.
    // Ants (D-C38): Free = on the mound, OnTrail = on an ant road (`trail`, `along` m from the mound, `back` = homeward).
    enum class Task : u8 { Free, ToFlower, OnFlower, ToNest, InNest, OnTrail } task = Task::Free;
    int trail = -1;      // ants: road taken or headed for (-1: none)
    float along = 0;     // ants: m along the road; on the mound: distance from the center (m)
    float angle = 0;     // ants on the mound: direction from the center (rad)
    bool back = false;   // ants: homeward; on the mound: going inside
    bool load = false;   // ants: carrying a needle, twig or prey home
    dvec3 goal{0};
    float stay = 0;
    int visits = 0, trips = 0;
    // Air-breathers (D-C30): seconds to the next breath, progress of the surfacing arc (-1: none), leaping, start depth.
    float breathIn = 0, arc = -1;
    bool leap = false;
    double arcFrom = 0;
};
struct School {
    std::vector<SchoolFish> fish;
    float spread = 1.0f;          // current spacing factor (fleeing: wider)
    double surface = 0, bottom = 0; // water column at the center (level-0 voxels)
    float depth = 0;              // m below the surface
    // Ants (D-C38): mound radius and height (m, from the anthill model), the roads as points every TRAIL_STEP m
    // from the mound's foot (level-0 voxels); from `climb` on the road goes up a trunk that faces `trunkYaw`.
    struct Trail {
        std::vector<dvec3> pts;
        size_t climb = SIZE_MAX;
        float trunkYaw = 0;
    };
    float moundR = 0, moundH = 0;
    std::vector<Trail> trails;
    // The dome's surface, one cell per level-0 voxel around the center (side `domeN`), in voxels above the center's
    // foot; from the voxels of a worldgen anthill (`voxelMound`, no prop drawn) or from `anthillHeight` for the prop.
    std::vector<float> dome;
    int domeN = 0;
    bool voxelMound = false;
};

// A mole (D-C40): lives under the ground, the hills it pushes up are props (no voxels). The Transform follows the
// tunnel just under the surface; the mole is drawn only while it shows itself on a hill or walks above ground.
struct MoleHill {
    dvec3 pos{0};     // foot (level-0 voxels, on the ground)
    float yaw = 0;
    float grown = 1;  // 0..1 of the full size
    float age = 0;    // s since it was finished (older hills look settled and grassed over)
    int model = 0;    // index into the species' models (prop "molehill")
    bool fading = false; // flattening (too many hills): shrinks and goes
};
struct Mole {
    std::vector<MoleHill> hills;
    bool seeded = false;  // the older hills of its range are placed (once the voxels are loaded)
    bool under = true;    // in the tunnels (else above ground: walking, or coming up / digging in)
    dvec3 tunnel{0};      // level-0 voxels: the surface point above the tunnel end
    float heading = 0;    // rad, direction of the tunnel (yaw convention)
    float toNext = 2.0f;  // m of tunnel until the next hill
    int pushing = -1;     // hill being pushed up
    float burst = 0;      // s left of the current push
    float pauseIn = 0;    // s until the next push
    bool showing = false; // the current push shows snout and paws
    float burstLen = 1;   // s the current push lasts
    float emerge = 0;     // 0..1 out of the ground (coming up to walk, digging in again)
    float stuck = 0;      // s without a usable tunnel step (turns around)
    bool travel = false;  // along old tunnels to `goal` (the nest, the newest hill)
    dvec3 goal{0};
    bool wasDigging = false;
    dvec3 lastPlayer{0};
    float quiet = 100;    // s since footsteps were felt close by
};
// Drawn size of a molehill while it grows (D-C40): a small heap at once, then up to the full model.
inline float moleHillScale(float grown) { return 0.3f + 0.7f * grown; }

// Utility AI state.
struct Brain {
    int action = -1;                 // index into SpeciesDef::actions
    float actionTime = 0, actionDuration = 0;
    float thinkIn = 0;               // seconds to the next decision
    float forced = 0;                // seconds left of an action forced by the console (danger still interrupts)
    std::array<float, MAX_ACTIONS> cooldown{}; // seconds; a finished action scores lower for a while
    std::array<float, MAX_ACTIONS> score{};    // last scores (debug)
    float soundIn = 0;               // seconds to the next repeated sound of the action
    dvec3 target{0};
    bool hasTarget = false;
    float pauseIn = 0;               // forage/wander: standing between short walks
    float stuckTime = 0;
    entt::entity leader = entt::null; // follow target (fawn -> doe, herd member -> first of the group)
    // Path (NavGrid) towards the current ground goal.
    std::vector<dvec3> path;
    size_t pathIndex = 0;
    dvec3 pathGoal{1e30};
    float pathAge = 0;
    bool pathPartial = false, pathFailed = false;
    // Hunting (D-C9): the prey chosen by perception, rush and eating timers.
    float rushTime = 0;              // s since the rush began (0: still stalking)
    float eatIn = 0;                 // s of eating left after a catch
    float huntPause = 0;             // s: after a failed hunt the hunter does not start the next at once
    float listenIn = -1;             // mouse leap: s of listening left (-1: not listening)
    bool leaping = false;            // mouse leap in the air
    float sparTime = 0, sparPause = 0; // sparring stags: s antlers locked, s until the next fight
    float zigSide = 1.0f;            // side of the next hook in a zigzag flight
};

// Home place (hole, burrow ...): entrance found once per group in the loaded voxels (HomeDef).
struct Home {
    dvec3 entrance{0}; // level-0 voxels, on the ground
    bool found = false, searched = false;
    bool covered = false; // under roots/deadwood/stones (else in the open)
    dvec3 water{0};       // lodge: surface point of the water beside it (underwater entrance)
    // Models standing at the home (lodge, gnawed stumps): drawn once per home, no voxels, no collision.
    struct Prop {
        dvec3 pos{0};
        float yaw = 0;
        int model = 0; // index into the species' models
    };
    std::array<Prop, 4> props;
    int propCount = 0;
};

struct Needs {
    float hunger = 0.3f, fatigue = 0.2f, wallow = 0.0f;
};

struct Perception {
    float senseIn = 0;
    float threat = 0, alarm = 0;  // 0..1
    float sensed = 0;             // own threat before group contagion (only this is passed on)
    float threatDistance = 1e9f;  // m
    dvec3 threatPos{0};
    bool threatVisible = false;
    int threatSpecies = -1;       // -1: the player, else the predator's species
    float predator = 0;           // threat from predators only (input `predator`)
    float heard = 0;              // loudest warning call in range (input `heardAlarm`, D-C12)
    float habit = 0;              // 0..1 getting used to a player who stands still (senses.habituate)
    float lastPlayerDistance = 1e9f; // m, distance of the main danger at the last sensing (habituation)
    int lastThreatSpecies = -1;
    entt::entity prey = entt::null; // best noticed prey (hunters)
    float preyScore = 0;          // input `prey`
    entt::entity rival = entt::null; // nearest grown male of the own species (males with a `spar` action)
    float rivalScore = 0;            // 0..1 closeness
    entt::entity mob = entt::null;   // owl or bird of prey worth harassing (input `raptor`)
    float mobScore = 0;
    float harass = 0;                // being mobbed: rises with every pass, felt as a threat
    dvec3 harassPos{0};
    dvec3 carrionPos{0};             // nearest remains of a kill (input `carrion`)
    float carrion = 0;
    float preyDistance = 1e9f;    // m
    float temperature = 0.5f, nearWater = 0.0f, nearMud = 0.0f;
    float random = 0.5f;
};

// Kinematic motion (everything that is not ground physics).
struct Motion {
    enum class Mode : u8 { Ground, Air, Climb, Perch, Water, Hidden };
    Mode mode = Mode::Ground;
    Mode landing = Mode::Ground; // mode after the current flight
    bool physics = false;   // CharacterBody active (walkers/climbers on the ground near the player)
    // Ballistic or flight segment from -> to (hop, jump, flight), parameter t in seconds.
    bool moving = false;
    dvec3 from{0}, to{0};
    float t = 0, duration = 0, arc = 0; // arc: apex height in voxels
    float hopIn = 0;                    // pause before the next hop
    // Climbing: trunk axis (x, z) and the target height.
    dvec3 trunk{0};
    double climbTarget = 0;
    bool hasTree = false;
    dvec3 tree{0};          // a trunk voxel near the home (climbers, perch search)
    dvec3 water{0};         // a water surface point near the home (frogs)
    bool hasWater = false;
    u8 departing = 0;         // migrants leaving (D-C24): 1 about to go, 2 on the way out
    bool waterFrozen = false; // the water was frozen over (D-W25): no water now, looked for again after `waterRetry` s
    float waterRetry = 0.0f;
    dvec3 mud{0};           // a mud wallow near the home (boars, D-C8)
    bool hasMud = false, mudSearched = false;
    bool curled = false;    // rolled up (hedgehog): no prey for hunters
    bool sparring = false;  // antlers locked with a rival right now
    bool wallowing = false; // lying in the mud right now
    bool inHome = false;    // hidden in its home (mode Hidden)
    bool digging = false;   // mole pushing soil up through a hill (D-C40)
    // Soaring (birds of prey): circling on a thermal around `circle` (level-0 voxels) at `circleAlt` m above ground.
    bool soaring = false;
    // Hovering (kestrel, D-C39): over `circle` at `circleAlt` m for `hoverLeft` s more, then lower or on to the next spot.
    bool hovering = false;
    float hoverLeft = 0;
    // Building of a ledge bird (kestrel, D-C44): its anchor on the ground; the ledges on it are searched once its voxels are loaded.
    dvec3 building{0};
    bool hasBuilding = false;
    bool buildingPending = false; // the lookup is still running
    dvec3 nest{0};          // wading birds with a nest site (stork, D-C36): on top of it
    bool hasNest = false;
    int ascent = 0;         // song flight (skylark): 0 none, 1 climbing, 2 hovering, 3 coming down
    dvec3 circle{0};
    float circleAngle = 0, circleRadius = 20, circleAlt = 30;
    float strike = 0;       // s left of a stab with the beak (herons) or a slap with the tail (beavers)
    float chew = 0;         // s left of eating a fish (otters)
    // Plunge dive (gannet, D-C51): 1 climbing above the school, 2 diving, 3 under water, 4 coming up; `plungeLeft` s under water.
    u8 plunge = 0;
    float plungeLeft = 0;
    float diveDepth = 0;    // m below the surface while hunting a school under water (seals, D-C54)
    float diveTime = 0;     // s of this dive (breath)
    float seaFear = 0;      // s left of keeping out of the water after an orca or shark was about (seals, D-C52)
    bool sliding = false;   // on the belly down the bank (otters)
    dvec3 slideTo{0};       // where the slide ends in the water
    float speed = 0;        // m/s actually moved (animation)
    dvec3 lastPos{0};
};

struct CreatureAnim {
    AnimState state;
    PoseKind last = PoseKind::Stand;
    int footfall = 0; // last footfall index of the gait cycle (footsteps)
};

} // namespace game::creatures
