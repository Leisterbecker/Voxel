#pragma once
// Species definitions from assets/creatures.json: body plan, locomotion, habitat, senses, appearance and the
// utility-AI actions with their considerations (docs/CREATURES.md).
#include "core/Types.hpp"
#include "world/Site.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <string>
#include <unordered_map>
#include <vector>

namespace game::creatures {

using namespace vox;

// Inputs of the considerations (all 0..1 except Hour 0..24).
// NearMud: 1 at the wallow .. 0 at mudDistance or without one; WallowNeed: grows with wallowPerMinute.
// Prey: best noticed prey (preference x closeness, D-C9); Predator: threat coming from predators only.
// HeardAlarm: loudest warning call of another animal in range (1 at the caller .. 0 at its range, D-C12).
enum class Input : u8 {
    Threat, Alarm, Hunger, Fatigue, Daylight, Rain, Temperature, InWater, NearWater, OnTree, OnGround,
    GroupDistance, Young, Male, Random, Hour, NearMud, WallowNeed, Prey, Predator, HeardAlarm, Season, Rival, Raptor, Carrion, Count
};
const char* inputName(Input i);

// Piecewise linear curve through (x, y) points, clamped at the ends.
struct Curve {
    std::vector<vec2> points;
    float operator()(float x) const;
};

enum class ActionType : u8 { Idle, Wander, Forage, Alert, Flee, Rest, Call, Follow, Climb, Perch, Wallow, Hunt, Spar, Mob, Dig }; // Dig: moles under the ground (D-C40)
const char* actionTypeName(ActionType t);

enum class Gait : u8 { Stand, Walk, Hop, Trot, Run, Fly, Swim, Climb };
const char* gaitName(Gait g);

// Life stages: every species has all three (creatures.json -> "ages" is mandatory), each with its own look.
enum class Age : u8 { Baby, Juvenile, Adult };
const char* ageName(Age a); // "baby", "juvenile", "adult"
struct AgeDef {
    std::string label;      // "Kitz", "Jaehrling" ...
    float scale = 1.0f;     // body size relative to adults
    float chance = 0.0f;    // a group has a brood of this stage with this probability
    ivec2 count{1, 1};      // animals per brood
    bool follows = false;   // stays with the mother (action `follow`)
    bool nest = false;      // birds: stays in the nest where it hatched (skylark chicks on the ground)
};

struct ActionDef {
    std::string id;
    ActionType type = ActionType::Idle;
    float weight = 1.0f;
    vec2 duration{5, 10};
    Gait gait = Gait::Walk;
    float radius = 5.0f;    // wander/forage: distance of the next target
    float distance = 20.0f; // flee: how far to run
    std::string sound;      // key into SpeciesDef::sounds
    float soundChance = 0.0f; // one-shot when the action starts (if no interval)
    vec2 interval{0, 0};      // repeated sound while the action runs
    bool perch = false;       // birds: do it from a perch
    bool tree = false;        // climbers: do it in a tree
    bool water = false;       // hoppers: do it in / towards water
    bool home = false;        // flee/rest: into the home (burrow, hole) and stay hidden there
    Age minAge = Age::Baby;   // youngest stage that does this (singing, soaring: adults)
    Age maxAge = Age::Adult;  // oldest stage that does this (young moles roaming above ground, D-C40)
    float warn = 0.0f;        // m: while it runs with alarm, a warning call heard this far by every listening species
    float zigzag = 0.0f;      // flee (walkers): hooks of this angle (rad), alternating sides (hare)
    bool uphill = false;      // flee (walkers): up the slope onto higher, steeper ground (chamois, D-C41)
    bool curl = false;        // alert: roll up into a ball of spines, hunters give up (hedgehog)
    bool crouch = false;      // alert: press flat instead of standing up (hare in its form)
    bool dive = false;   // swimmers, forage: fishing dives, comes up with a fish now and then
    bool slide = false;  // swimmers, wander: climbs the bank and slides down into the water
    bool lookout = false; // rest/idle (walkers): lie in wait on the highest spot nearby (lynx on a rock, D-C29)
    bool travel = false;  // walkers, wander: head for the home whenever it is more than 30 m away (pack on its route, D-C37)
    bool soar = false;    // wading birds, wander: circle on a thermal like the buzzard (stork, D-C36)
    bool nest = false;    // wading birds with a nest site: do it standing on the nest (clattering, roosting)
    vec2 hover{0, 0};     // birds, wander in flight: hover (Rüttelflug) this many m above open ground, spot after spot (kestrel, D-C39)
    vec2 ascend{0, 0};    // birds, call: song flight up to this height above the ground (m), singing while it hovers (skylark)
    vec2 seaFlight{0, 0}; // swimming birds, wander in flight: cruise this many m above the open sea, looking for schools (gannet, D-C51)
    std::vector<std::pair<Input, Curve>> considerations;
};

enum class Locomotor : u8 { Walker, Hopper, Climber, Bird, Swimmer, Fish, Swarm }; // Swarm: a flying school (bats, fireflies, D-C26) // Swimmer: otter, beaver (surface, dive, waddle); Fish: a school (D-C25)

struct SexDef {
    std::string id, label;
    float share = 0.5f;
};

// Predator-prey relation (D-C9): what a species hunts and how. Prey species learn their predators from this.
struct DietDef {
    std::vector<std::pair<int, float>> prey; // species index, preference 0..1
    float huntRange = 25.0f;   // m: prey noticed up to this distance (scaled by light like the senses)
    float pounce = 4.0f;       // m: stalking ends, the rush begins (walkers)
    float catchDistance = 0.5f; // m
    float stalk = 0.5f;        // stalking speed as a share of the walking speed
    float rushTime = 4.0f;     // s: a rush that does not catch gives up
    float eatSeconds = 20.0f;  // s: eating after a catch
    float satiety = 0.7f;      // hunger removed by one catch
    float stealth = 1.0f;      // how easily prey notices this hunter (heron: stands still like a reed)
    float dive = 2.5f;         // m: swimmers (seals) catch fish of a school this far below them (D-C47); plunge divers: how deep they reach
    vec2 plunge{0, 0};         // m above the water where plunge divers (gannet, D-C51) fold their wings and dive; 0 = none
    float plungeCatch = 0.5f;  // chance that one plunge into a school brings up a fish
    // Pack hunting (wolves, D-C29): the group shares one prey; drivers rush it, flankers circle to the far side first,
    // all rush together and the pack eats at the kill.
    bool pack = false;
    float flank = 12.0f;       // m beyond the prey where flankers go before the rush
    // Big prey (D-C29): chance to bring down a grown animal of that species on contact (else it breaks free).
    std::vector<std::pair<int, float>> overpower;
    // Mouse leap (fox): small prey is not rushed but stalked to `leapDistance`, listened for, then jumped onto.
    std::vector<int> leapPrey; // species index
    vec2 leapDistance{1.0f, 2.5f}; // m
    vec2 leapListen{0.8f, 2.0f};   // s standing still before the leap
    float leapHeight = 0.7f;       // m apex of the arc
    bool hunts() const { return !prey.empty(); }
    bool plunges() const { return plunge.y > 0; }
    bool leaps(int species) const;
};

// Home place (CREATURES_PLAN, Phase 1): where a creature hides and sleeps (hole, burrow ...). Searched in the
// loaded voxels around the home point once per group; actions with `home` lead there, the creature disappears.
struct HomeDef {
    std::string type;               // "" = none; "hole" (mouse hole under roots, deadwood, stones),
                                    // "lodge" (beaver: visible heap of sticks at the water's edge, entered from below)
    std::string label;
    float radius = 6.0f;            // m around the home point
    std::vector<std::string> near;  // material patterns beside the entrance; empty = anywhere
    bool open = true;               // nothing suitable: the entrance is in the open ground at the home point
    float hideDistance = 0.3f;      // m: this close the creature slips in
    bool hide = true;               // slips in and disappears (hole, sett); false: lies in it visibly (hare's form)
    float bank = 0.0f;              // m: wanted rise of the ground within 1.5 m beside the entrance (setts in banks)
    vox::SiteRule site;             // wanted site (worldgen site windows: moisture, sand, rock ...), soft
    bool has() const { return !type.empty(); }
};

// Hops of hoppers (length and pause per gait); without it the frog values apply.
struct HopDef {
    bool set = false;
    vec2 length{0.12f, 0.3f}, pause{1.5f, 5.0f}; // forage
    vec2 fleeLength{0.5f, 0.9f}, fleePause{0.05f, 0.25f};
    float arc = 1.0f;     // apex scale (frog 1)
    float maxRise = 0.45f; // m
};

struct SpeciesDef {
    std::string id, label;
    std::string body;   // model generator: deer, bird, frog, squirrel
    Locomotor locomotor = Locomotor::Walker;
    float modelVoxel = 0.02f; // m per model voxel (models are finer than the world grid)
    float colliderWidth = 0.4f, colliderHeight = 0.8f, stepHeight = 0.3f, jumpHeight = 1.0f; // m
    std::unordered_map<std::string, float> speeds; // walk, trot, run, hop, fly, swim, climb, turn (rad/s)
    float speed(Gait g) const;
    float turnRate() const;

    // Habitat
    std::unordered_map<std::string, float> biomes; // biome name -> suitability
    float village = 0.0f;     // suitability inside villages (gardens)
    float edge = 1.0f;        // forest-edge preference (walkers)
    bool needsTrees = false;
    bool pond = false;        // spawns at the banks of ponds/lakes
    bool sea = false;         // spawns in or at the sea (D-C30): schools in open water of `school.minDepth`, swimmers on the coast
    vec2 seaTemp{-100.0f, 100.0f}; // annual mean sea temperature (deg C) where it lives (mantas: warm seas, D-C33)
    vec2 tempMean{-100.0f, 100.0f}; // annual mean air temperature (deg C) at the bank where pond species live (no trout in mangroves, D-C57)
    std::vector<std::string> seaCharacters; // sea floor characters (underwater.json sea.characters) where it lives; empty = any (D-C45)
    bool river = false;       // pond species: rivers and streams count too
    float cliff = 0.0f;       // m: coast birds (gannet colony, D-C51) settle only on ground this high above the sea nearby
    float waterDistance = 4.0f;
    float mudDistance = 0.0f; // m; > 0: looks for a mud wallow (worldgen ground flags) within this distance of home
    float siteChance = 1.0f;  // pond species: share of the shore cells that are settled at all
    bool farSeen = false;     // conspicuous birds (crow, buzzard): settled as far as the voxels are loaded
    ivec2 spawnSites{2, 4};   // pond species: banks per cell checked
    float density = 0.5f;     // groups' individuals per hectare (suitability 1)
    // Herds by sex and season (red deer): one is picked per group, weight x season curve; replaces `group`.
    struct HerdDef {
        std::string id;
        float weight = 1.0f;
        ivec2 male{0, 0}, female{0, 0};
        Curve season; // over the year phase (0 midwinter, 0.5 midsummer)
    };
    std::vector<HerdDef> herds;
    std::vector<int> mobs;    // species it harasses until they leave (crows and jays: owls, buzzards)
    bool scavenges = false;   // finds the remains of kills
    ivec2 group{1, 1};        // adults per group (broods come on top, `ages`)
    float homeRadius = 30.0f;
    float spawnRadius = 0.0f;     // m; > 0: small animals live only this close to the player (own spawn layer)
    vec2 perchHeight{2.5f, 5.5f}; // birds: search height for perches above the ground (m)
    // Swimming birds (ducks) and swimmers: live on open water, actions with `water` are done afloat.
    bool swims = false;
    float draft = 0.0f;           // m from the feet up to the waterline
    float swimDepth = 0.2f;       // m of water needed to swim
    // Wading birds (herons): stalk and lurk on foot in shallow water, roost and nest in trees.
    bool wades = false;
    vec2 wadeDepth{0.04f, 0.22f};  // m of water sought for fishing; deeper water is not entered
    // Nest site of wading birds (D-C36): "" (herons: chicks in a tree near the water), "top" (storks: on the highest
    // crown or roof within `nestRadius`, the pair and its chicks share it).
    std::string nestSite;
    float nestRadius = 45.0f;
    // Ledges (kestrel, D-C44): birds whose range lies near a place of one of these kinds (towers, ruins, farmsteads, the
    // village; kinds of pointsOfInterest) within `ledgeRadius` m move their home to it, perch and roost on its tops and
    // ledges (share `ledgeShare` of the perch flights).
    std::vector<std::string> ledges;
    float ledgeRadius = 0.0f, ledgeShare = 0.7f;
    float wingBeat = 0.0f;        // birds: wing beats per second in flapping flight (0 = 13, small songbirds)

    // Senses
    float alertDistance = 30.0f, fleeDistance = 15.0f, hearing = 1.0f, nightVision = 0.5f, groupAlarm = 0.5f;
    float heardAlarm = 0.0f; // how much warning calls of other animals alarm this species (0 = ignores them)
    float habituate = 0.0f;  // s: a player standing still (not coming closer) is feared less and less over this time (0 = never)
    float hungerPerMinute = 0.1f, fatiguePerMinute = 0.05f, wallowPerMinute = 0.0f;

    std::vector<SexDef> sexes;
    std::array<AgeDef, 3> ages; // by Age; Adult: scale 1
    const AgeDef& ageDef(Age a) const { return ages[static_cast<size_t>(a)]; }
    float ageScale(Age a) const { return ages[static_cast<size_t>(a)].scale; }
    int variants = 6; // baked model variants per sex (a third of it per young stage)
    // Footsteps (walkers): footfalls per gait cycle, loudness and pitch (young: higher, quieter), from which speed.
    int stepsPerCycle = 0; // 0 = silent feet
    float stepGain = 0.5f, stepPitch = 1.0f, stepMinSpeed = 0.25f, stepRustle = 0.6f;
    nlohmann::json appearance;
    // Antlers through the year (D-C23), year phases (0 midwinter): cast, growing in velvet from `grow`, full size in velvet
    // from `full`, velvet rubbed off at `clean`; each animal up to `spread` earlier or later.
    struct AntlerCycle {
        bool has = false;
        float cast = 0.19f, grow = 0.23f, full = 0.5f, clean = 0.6f, spread = 0.04f;
        int stageAt(float season, float personal) const; // 0 hard, 1 growing, 2 full in velvet, 3 cast; personal 0..1
    } antlers;
    // Migrants (D-C24): share of the groups present over the year phase; empty = always all.
    Curve presence;
    // Fish (D-C25): one creature is a school of `size` fish (babies: `fry` times as many) within `radius` m, swimming
    // `depth` m below the surface; `lake`/`river` (habitat) say in which waters.
    struct SchoolDef {
        ivec2 size{1, 1};
        float fry = 2.0f, radius = 1.0f;
        vec2 depth{0.3f, 2.0f};
        vec2 height{1.0f, 4.0f}; // swarms in the air: m above the ground
        vec2 babyHeight{1.0f, 4.0f}; // babies (firefly larvae: on the ground)
        float jitter = 0.25f;    // wobble of each member (m), bats zigzag
        float beat = 4.0f;       // wing beat / glow rhythm of each member (rad/s)
        // Flower visitors (bees, bumblebees, D-C27): members fly from flower to flower near the center, sit for `visit`
        // seconds, and after `trips` flowers fly back to the nest and stay in it a while. Babies stay near the nest.
        bool flowers = false;
        std::string nest;        // "" (hide where it is), "tree" (a hole in a trunk nearby), "ground" (at the spawn point)
        vec2 visit{2.0f, 6.0f};  // s on a flower
        ivec2 trips{0, 0};       // flowers before going back to the nest (0 = never)
        vec2 inNest{3.0f, 10.0f}; // s in the nest between trips
        bool babyCrawls = false; // babies are caterpillars: each sits on a plant top and feeds (butterflies, D-C28)
        // Ants (D-C38), nest "mound": a heap of needles (prop "anthill") on a sunny spot near the spawn point; members walk
        // on its surface and along `trails` ant roads of `trailLength` m (up tree trunks they meet), outbound on one side,
        // home on the other, often with a load. Babies (small workers) and juveniles (callows) stay on the mound.
        ivec2 trails{2, 4};
        vec2 trailLength{5.0f, 15.0f};
        float drawDistance = 0.0f; // m; > 0: members are drawn only this close (tiny), the mound further
        // Air-breathing swimmers (porpoises, dolphins, whales, D-C30): every member rises to the surface in an arc every
        // `breathe` seconds (arcTime s, centre `crest` m above the surface at the top), sometimes leaping out
        // (`leap` chance, `leapHeight` m). Spawns only where the sea is `minDepth` m deep.
        vec2 breathe{0.0f, 0.0f};
        float arcTime = 1.5f, crest = -0.1f, leap = 0.0f, leapHeight = 1.0f, minDepth = 0.0f;
        // Under attack (D-C47): `ball` schools (herring, mackerel) crowd into a tight, milling bait ball and rise; the
        // others flash apart. Either way the fish closest to the hunter dart away from it.
        bool ball = false;
        bool bottom = false; // bottom dwellers (octopus, D-C32): `depth` is the height above the sea floor; resting hides in a crevice
    } school;
    bool lake = true;
    bool migrates() const { return !presence.points.empty(); }
    // Roaming packs (wolves, D-C37), the middle stage of the simulation (D10): packs live on a coarse grid of `cell` m,
    // one in a cell with `chance` where the territory is wooded enough (`woods`), each with a territory of `territory` m radius.
    // Far from the player a pack is only a point that travels between waypoints at `speed` m/s times the `active`
    // curve over the hour, howls (`howl` over the hour) for up to `howlRange` m; within `near` m its animals appear,
    // beyond `far` m they become a point again. The species is not spawned by the cells.
    struct PackDef {
        bool has = false;
        float cell = 18000.0f, chance = 0.5f;
        vec2 territory{5000.0f, 9000.0f};
        float speed = 2.0f, near = 80.0f, far = 105.0f, howlRange = 3000.0f;
        float woods = 0.45f; // territory: mean of land 0.3 and woods (8 m and higher) 1 over nine points at least this
        Curve active, howl;
        vec2 howlEvery{40.0f, 140.0f}; // s between far howls while `howl` is 1
    } pack;
    // Moles (D-C40): live under the ground, seen only by their hills. Actions of type `dig` drive a tunnel at `dig` m/s
    // through the home range and push up a hill (prop "molehill") every `spacing` m; a hill grows in bursts of `burst` s
    // every `pause` s by `growth` of its size, and in `show` of the bursts the mole shows snout and paws on top. The range
    // starts with `start` older hills along its tunnels; beyond `maxHills` the oldest flatten and go. Every other action
    // but `wander` is done underground (resting in the nest at the home point); `wander` comes up and walks.
    struct MoleDef {
        bool has = false;
        float dig = 0.05f;          // m/s driving a new tunnel
        float tunnel = 0.25f;       // m/s along old tunnels (to the nest)
        vec2 spacing{1.2f, 3.0f};   // m of tunnel between two hills
        vec2 burst{1.2f, 2.4f}, pause{3.0f, 9.0f};
        float growth = 0.14f, show = 0.35f;
        float sense = 6.0f;         // m: footsteps closer than this make it stop and keep down
        int maxHills = 16;
        ivec2 start{5, 12};
        float radius = 0.0f;        // m of the hill field around the home (0: homeRadius)
    } mole;
    std::unordered_map<std::string, std::string> sounds; // key -> sound event name
    std::vector<ActionDef> actions;
    DietDef diet;
    HomeDef home;
    HopDef hop;
    std::vector<int> predators; // species that hunt this one (derived from their diets)
};

struct PopulationSettings {
    float cellSize = 24, spawnRadius = 70, despawnRadius = 95, physicsRadius = 42;
    int maxCreatures = 80, spawnChecksPerFrame = 3;
    float thinkHz = 3, senseHz = 5;
};

struct CreatureConfig {
    PopulationSettings population;
    std::vector<std::string> trunkPatterns, foliagePatterns, flowerPatterns, anthillPatterns, moleSoilPatterns;
    // Biomes the species do not name: how much they are like others (biome -> [(known biome, weight)]).
    std::unordered_map<std::string, std::vector<std::pair<std::string, float>>> biomeLike;
    std::vector<std::string> wooded; // biomes with a closed canopy (forest edge = wooded next to open)
    std::vector<SpeciesDef> species;
    static CreatureConfig fromJson(const nlohmann::json& j); // throws on unknown names
    int find(const std::string& id) const;                   // -1 if missing
};

bool matchPattern(const std::string& pattern, const std::string& name); // '*' wildcards

} // namespace game::creatures
