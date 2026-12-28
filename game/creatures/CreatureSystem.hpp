#pragma once
// Creature system (docs/CREATURES.md): spawns animals around the player from (seed, cell, species), and runs
// perception -> utility AI -> motion -> animation -> sound for every creature entity. Ground physics goes through
// the shared movement system (game/Movement); flight, hops and climbing are kinematic here.
//
// Simulation levels (D10, D-C1): only the near level (full entities) exists so far. Cells are filled
// deterministically, so walking away and back brings the same animals to the same homes.
#include "Creature.hpp"
#include "core/Hash.hpp"
#include "CreatureModels.hpp"
#include "Species.hpp"
#include "audio/AudioTypes.hpp"
#include "render/VoxelInstances.hpp"
#include "ai/NavGrid.hpp"

#include <entt/entt.hpp>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vox {
class JobSystem;
class World;
class MaterialRegistry;
class WorldGenerator;
} // namespace vox

namespace game {
struct Transform;
}

namespace game::creatures {

// Everything the creatures look at in one update. Pointers stay valid during the call.
struct CreatureContext {
    const World* world = nullptr;
    const MaterialRegistry* materials = nullptr;
    const WorldGenerator* generator = nullptr;
    float voxelSize = 0.1f;
    double time = 0;   // seconds
    float dt = 0;
    float hour = 12;
    float daylight = 1; // 0 night .. 1 day (Sky)
    float rain = 0;     // 0..1 (rain + snow of the weather state)
    // The player as the (only) threat so far.
    dvec3 player{0};    // feet, level-0 voxels
    dvec3 playerVelocity{0}; // voxels/s
    bool playerSneaking = false;
    bool playerFlying = false;
    float season = 0.5f; // year phase at the place: 0 midwinter, 0.25 spring, 0.5 midsummer, 0.75 autumn
    entt::entity playerEntity = entt::null;
    JobSystem* jobs = nullptr; // slow lookups (kestrel buildings, D-C44) run here; null: at once
};

// One creature for the renderer (rendering interface, D-C2): parts with part -> world transforms (meters,
// relative to `origin`, which the renderer may choose, e.g. its render origin).
struct CreatureInstance {
    const CreatureModel* model = nullptr;
    dvec3 position{0}; // feet, level-0 voxels
    float yaw = 0;
    std::vector<mat4> parts; // part space (model voxels, origin = pivot) -> creature space (model voxels)
    float modelVoxel = 0;    // m per model voxel
};

class CreatureSystem {
public:
    // `findSound` maps a sound event name to an id (NO_EVENT if missing); may be empty (headless test).
    CreatureSystem(const nlohmann::json& config, const MaterialRegistry& materials, u64 worldSeed, float voxelSize);

    void setSoundLookup(std::function<audio::EventId(const std::string&)> find);
    // Footsteps: the game plays the step sound of the ground's acoustic category (and the rustle of plants at the
    // legs) like for the player (PlayerAudio). Empty in headless tests: steps are only counted.
    std::function<void(MaterialId ground, MaterialId plant, dvec3 position, float gain, float pitch)> footstep;
    void update(entt::registry& registry, const CreatureContext& ctx);
    // Spawns `count` creatures of a species near `pos` (console, tests). Returns how many were placed.
    // `distance` > 0: within that many meters in front of `yaw` (close-ups of small animals), else 3-10 m around.
    int spawnNear(entt::registry& registry, const CreatureContext& ctx, const std::string& species, int count, dvec3 pos,
                  double distance = 0.0, float yaw = 0.0f, int age = -1); // age: Age or -1 = mixed
    void clear(entt::registry& registry);
    // Console/tests: every creature (of `species`, empty = all) that has the action `actionId` does it for `seconds`.
    int forceAction(entt::registry& registry, const CreatureContext& ctx, const std::string& actionId, const std::string& species, float seconds);

    bool enabled = true;
    float densityScale = 1.0f; // console: creatures.density
    bool debug = false;        // labels in the overlay
    float seasonOverride = -1.0f; // console: creatures.season (0..1, -1 = calendar)
    float timeScale = 1.0f;       // console: creatures.timeScale (0 = frozen, for close-ups)
    bool ignorePlayer = false; // console: creatures.ignorePlayer (screenshots, watching behaviour up close)

    const CreatureConfig& config() const { return cfg_; }
    const SpeciesDef& species(int i) const { return cfg_.species[i]; }
    const CreatureModel& model(const Creature& c) const { return models_[c.species][drawModel(c)]; }
    static int drawModel(const Creature& c) { return c.coat >= 0 ? c.coat : c.model; }
    const std::vector<CreatureModel>& models(int species) const { return models_[species]; }
    size_t count() const { return count_; }
    std::string describe(entt::registry& registry, entt::entity e) const; // one-line status
    void instances(entt::registry& registry, dvec3 camera, double maxDistance, std::vector<CreatureInstance>& out) const;

    // --- Rendering through the ray marcher's voxel instances (D-R3) ---
    // Adds every palette color of every baked model as a material ("vox_default" + color). Call while loading the
    // assets, before the material table goes to the GPU; the same config and seed always add the same materials.
    static void addMaterials(MaterialRegistry& materials, const nlohmann::json& config, u64 seed);
    // `registerModel` uploads one rigid part (voxel values = material ids) and returns its id, or -1 if the renderer
    // is full. Parts are registered when a variant is first drawn.
    void bindRenderer(MaterialRegistry& materials, std::function<int(const VoxelModel&)> registerModel);
    bool rendererBound() const { return static_cast<bool>(registerModel_); }
    // One instance per visible part, nearest creatures first.
    void renderInstances(entt::registry& registry, dvec3 camera, double maxDistance, std::vector<VoxelInstance>& out);
    int registeredParts() const { return registeredParts_; }

    // --- Navigation (D-C5) ---
    vox::NavGrid* nav() { return nav_.get(); }
    struct MudStats {
        int searches = 0, found = 0;
        double ms = 0;
        std::vector<dvec3> spots; // level-0 voxels
    };
    MudStats mudStats() const {
        MudStats s{mudSearches_, 0, mudSearchMs_, {}};
        for (const auto& [k, v] : mudCache_)
            if (v.found) {
                ++s.found;
                s.spots.push_back(v.pos);
            }
        return s;
    }
    vox::NavAgent agentFor(int species, Age age) const;
    int pathRequestsPerFrame = 3;

    // Sound events that were triggered (for logs/tests): species, event key, count.
    struct SoundCount {
        std::string species, sound;
        int count = 0;
    };
    const std::vector<SoundCount>& soundCounts() const { return soundCounts_; }
    // Predator-prey (D-C9): called when a hunter catches its prey, before the prey disappears (game: sound,
    // statistics; later carcasses, scaring others). Counted per pair for tests.
    std::function<void(const SpeciesDef& hunter, const SpeciesDef& prey, dvec3 position)> onCatch;
    struct CatchCount {
        std::string hunter, prey;
        int count = 0;
    };
    const std::vector<CatchCount>& catchCounts() const { return catchCounts_; }
    // Homes (holes, burrows): searches, found (covered / open), times creatures slipped in.
    struct HomeStats {
        int searches = 0, found = 0, covered = 0, entered = 0;
        double ms = 0, maxMs = 0;
    };
    const HomeStats& homeStats() const { return homeStats_; }
    // Mouse leaps (D-C9 extended): started, caught.
    int leaps() const { return leaps_; }
    int sparFights() const { return sparFights_; }
    int mobbings() const { return mobbings_; }
    int remainsSeen() const { return remainsSeen_; }
    double remainsEaten() const { return remainsEaten_; }
    // Warning calls (D-C12): frames with a caller, alarms raised in listeners by a call.
    int warnCalls() const { return warnCalls_; }
    int departures() const { return departures_; }
    int fishTaken() const { return fishTaken_; }
    int flowerVisits() const { return flowerVisits_; } // flowers visited by bees and bumblebees (D-C27)
    int nestReturns() const { return nestReturns_; }   // members back in their nest
    int packKills() const { return packKills_; }       // kills by packs (D-C29)
    int brokeFree() const { return brokeFree_; }       // grown big prey that broke free
    int breaths() const { return breaths_; }           // surfacings of air-breathing swimmers (D-C30)
    int songFlights() const { return songFlights_; }   // song flights begun / landed again, highest climb (m) (D-C36)
    int songLandings() const { return songLandings_; }
    float songTop() const { return songTop_; }
    int hoverSpots() const { return hoverSpots_; }       // kestrel: hovering spots reached (D-C39)
    int hoverDrops() const { return hoverDrops_; }       // kestrel: steps down while hovering
    int nestVisits() const { return nestVisits_; }     // stork arrivals on the nest (D-C36)
    u64 buildingSearches() const { return buildingSearches_; } // kestrels looking for a tower or ruin (D-C44)
    u64 buildingsFound() const { return buildingsFound_; }
    u64 ledgeFlights() const { return ledgeFlights_; }
    double buildingMaxMs() const { return buildingMaxMs_; }
    int antLoads() const { return antLoads_; }         // loads carried into anthills (D-C38)
    int moleHills() const { return moleHills_; }       // molehills pushed up to full size (D-C40)
    int molePushes() const { return molePushes_; }     // pushes, of them shown with snout and paws
    int moleShows() const { return moleShows_; }
    int moleWalks() const { return moleWalks_; }       // moles that came up to walk above ground
    int seaLeaps() const { return seaLeaps_; }
    int seaRushes() const { return seaRushes_; }
    int baitBalls() const { return baitBalls_; }
    int plunges() const { return plunges_; }             // gannet dives into a school (D-C51)
    int plungeCatches() const { return plungeCatches_; }
    int seaFlights() const { return seaFlights_; }
    int hauledOut() const { return hauledOut_; }
    int seaDives() const { return seaDives_; }
    // Roaming packs (D-C37): the packs known around the player, for tests and the console.
    struct Pack {
        u64 id = 0;            // group key of its animals
        int species = -1;
        i64vec2 cell{0};
        dvec3 center{0};       // territory centre, level-0 voxels
        double radius = 0;     // territory radius, voxels
        dvec3 pos{0};          // where the pack is now (generator ground while it is only a point)
        u32 leg = 0;           // waypoint it is heading for
        dvec3 goal{0};
        bool present = false;  // its animals are spawned
        entt::entity voice = entt::null; // far howls: a bare sound emitter at the pack
        float howlIn = 0;
        double travelled = 0;  // m, as a point
        int visits = 0;        // times its animals appeared
    };
    const std::vector<Pack>& packs() const { return roaming_; }
    int farHowls() const { return farHowls_; }
    // Moves the nearest pack of the species to `pos`, heading for `around` (console, tests); false if none is known.
    bool callPack(const std::string& species, dvec3 pos, dvec3 around);
    int warnHeard() const { return warnHeard_; }
    int leapCatches() const { return leapCatches_; }

private:
    // --- Roaming packs (CreaturePacks.cpp, D-C37) ---
    void updatePacks(entt::registry& reg, const CreatureContext& ctx);
    dvec3 packWaypoint(const CreatureContext& ctx, const Pack& p, u32 leg) const;
    void spawnPack(entt::registry& reg, const CreatureContext& ctx, Pack& p);
    std::vector<Pack> roaming_;
    struct PackCell {
        i64vec2 cell{0};
        int species = 0;
    };
    std::vector<PackCell> packCells_; // cells of the pack grid still to look at (one per frame)
    void scanPackCell(const CreatureContext& ctx, const PackCell& pc);
    dvec2 packScanAt_{1e30, 1e30}; // player position (m) of the last scan of the pack grid
    int farHowls_ = 0;

    // --- Population (CreatureSystem.cpp) ---
    void updatePopulation(entt::registry& reg, const CreatureContext& ctx);
    void fillCell(entt::registry& reg, const CreatureContext& ctx, i64vec2 cell, int layer);
    entt::entity spawn(entt::registry& reg, const CreatureContext& ctx, int species, dvec3 pos, u64 seed, u64 group, Age age,
                       int sexIndex);
    float biomeSuitability(const SpeciesDef& sp, const CreatureContext& ctx, int biome) const;
    float suitability(const SpeciesDef& sp, const CreatureContext& ctx, dvec3 pos) const;
    // --- Perception and decisions ---
    void sense(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    void think(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    float input(entt::registry& reg, const CreatureContext& ctx, entt::entity e, Input in) const;
    void startAction(entt::registry& reg, const CreatureContext& ctx, entt::entity e, int action);
    void playSound(entt::registry& reg, entt::entity e, const std::string& key);
    // --- Motion per locomotor (CreatureMotion.cpp) ---
    void act(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    // Migrants (D-C24): whether a group is here at this time of year; leaving: birds fly off south, others go out of sight.
    bool present(const SpeciesDef& sp, const CreatureContext& ctx, u64 group) const;
    bool depart(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    void actWalker(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    void actHopper(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    void actClimber(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    void actBird(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    bool seaBird(entt::registry& reg, const CreatureContext& ctx, entt::entity e); // gannet: cruising and plunge diving (D-C51)
    void actWader(entt::registry& reg, const CreatureContext& ctx, entt::entity e); // herons: lurking in the shallows, stabbing
    void soar(entt::registry& reg, const CreatureContext& ctx, entt::entity e);     // circling on a thermal (buzzard, stork)
    void hoverFlight(entt::registry& reg, const CreatureContext& ctx, entt::entity e); // Rüttelflug over the field (kestrel, D-C39)
    void songFlight(entt::registry& reg, const CreatureContext& ctx, entt::entity e); // climbing, hovering, singing (skylark)
    void actSwimmer(entt::registry& reg, const CreatureContext& ctx, entt::entity e); // beaver: cruising, gnawing, diving
    void actFish(entt::registry& reg, const CreatureContext& ctx, entt::entity e);    // a school (D-C25)
    void actSwarm(entt::registry& reg, const CreatureContext& ctx, entt::entity e);   // bats, fireflies (D-C26)
    void actAnts(entt::registry& reg, const CreatureContext& ctx, entt::entity e);    // ants on mound and roads (D-C38)
    // Moles (D-C40): true while the mole is handled under the ground (walkers then return), false when it walks above.
    bool actMole(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    bool moleSoil(const CreatureContext& ctx, dvec3 p, double& groundY) const; // diggable soil under grass and litter
    bool moleHillFree(const Mole& mo, dvec3 p, double minM) const;
    void seedMoleHills(const CreatureContext& ctx, const Creature& c, Mole& mo) const; // the older hills of its range
    int moleHillModel(int species, u64 h, bool old) const;
    // Water a fish can be in (D-C25): liquid (not the frozen top), or a plant standing in water; the column through p.
    bool fishWater(const CreatureContext& ctx, i64vec3 v) const;
    bool fishColumn(const CreatureContext& ctx, dvec3 p, double& surface, double& bottom) const;
    bool pickFishTarget(const CreatureContext& ctx, const SpeciesDef& sp, dvec3 from, dvec3 around, float radius, vec2 depth, u64 seed,
                        dvec3& target, float maxWater = 1e9f) const; // maxWater: only where the water is at most that deep (m)
    // Takes the fish of a school nearest to `near`; the school is caught when it was the last one.
    bool takeFish(entt::registry& reg, entt::entity school, dvec3 near);
    // Where to strike at a prey: its position, or the fish of a school nearest to `from`.
    dvec3 preyPoint(entt::registry& reg, entt::entity prey, dvec3 from) const;
    entt::entity fishInReach(entt::registry& reg, dvec3 at, double reach) const; // a shallow school with a fish within reach m
    void actWaterBird(entt::registry& reg, const CreatureContext& ctx, entt::entity e); // ducks: afloat, waddling, take-off
    void animate(entt::registry& reg, const CreatureContext& ctx, entt::entity e);

    // --- World queries (level-0 voxels; CreatureMotion.cpp) ---
    bool loaded(const CreatureContext& ctx, dvec3 p) const;
    // Top of the first solid voxel at or below p (within maxDown voxels); liquid stops the scan if stopAtLiquid.
    bool groundBelow(const CreatureContext& ctx, dvec3 p, double maxDown, double& groundY, bool* liquid = nullptr,
                     bool stopAtLiquid = true) const;
    double terrainHeight(const CreatureContext& ctx, dvec3 p) const; // loaded voxels, else the generator surface
    bool findTree(const CreatureContext& ctx, dvec3 around, double radius, u64 seed, dvec3& trunk) const;
    // Flower visitors (D-C27): top of an open flower head (air above it) in a random column within radius (voxels),
    // `tries` columns; `top` is the air voxel above the head (where an insect sits).
    bool findFlower(const CreatureContext& ctx, dvec3 around, double radius, Rng& rng, int tries, dvec3& top, bool anyPlant = false) const;
    // Nest hole on the side of a trunk near `around` (the open voxel in front of the bark), for tree-nesting swarms.
    bool findTreeNest(const CreatureContext& ctx, dvec3 around, u64 seed, dvec3& nest) const;
    // Anthill (D-C38): a worldgen anthill of voxels nearby (center, radius and height in m), else a sunny, level spot with
    // wood near for the prop (radius 0).
    bool findMound(const CreatureContext& ctx, dvec3 around, u64 seed, const std::vector<dvec3>& taken, dvec3& site, vec2& voxelHill) const;
    void moundSurface(const CreatureContext& ctx, dvec3 center, School& s) const;
    void buildTrails(const CreatureContext& ctx, const SpeciesDef& sp, dvec3 mound, u64 seed, School& s) const;
    int anthillModel(int species, dvec3 at) const; // which anthill model stands at a mound (-1: none)
    int nestModel(int species, u64 h) const;       // which stork nest model (-1: none)
    bool findNestTop(const CreatureContext& ctx, dvec3 around, double radius, u64 seed, dvec3& nest) const; // stork: highest crown or roof
    struct BuildingLookup;
    // Kestrel (D-C44): the nearest tower or ruin, looked up in a job per 100-m cell (done = result there).
    const BuildingLookup* findBuilding(const CreatureContext& ctx, size_t species, dvec3 around);
    bool findLedge(const CreatureContext& ctx, dvec3 building, u64 seed, dvec3& ledge) const;                // a top or ledge on it
    void settleAtBuilding(const CreatureContext& ctx, Creature& c, Motion& m, dvec3 around);
    bool findPerch(const CreatureContext& ctx, dvec3 around, double radius, u64 seed, dvec3 away, dvec3& perch,
                   vec2 heights = vec2(2.5f, 5.5f)) const;
    bool findWater(const CreatureContext& ctx, dvec3 around, double radius, dvec3& water) const;
    // Water column at p (searched from 3 m above it): surface height (level-0 voxels) and depth in m.
    bool waterColumn(const CreatureContext& ctx, dvec3 p, double& surface, double& depth) const;
    // Frozen over or thawed (D-W25): checks the remembered water of a swimmer or frog, looks for open water elsewhere.
    // Lifts a body that the ice froze in onto the ice (p in level-0 voxels); false if there is no ice above it.
    bool liftOntoIce(const CreatureContext& ctx, dvec3& p) const;
    void checkIce(const CreatureContext& ctx, const SpeciesDef& sp, dvec3 pos, Motion& m, float dt) const;
    // Random open water (at least minDepth m, also 0.6 m around) within radius (voxels); `away` prefers that direction.
    bool wadeSpot(const CreatureContext& ctx, dvec3 p, double up, double down, double& ground, double& depth) const;
    bool findShallow(const CreatureContext& ctx, const SpeciesDef& sp, dvec3 around, double radius, u64 seed, dvec3 away, dvec3& spot) const;
    bool clearOfReeds(const CreatureContext& ctx, dvec3 surface) const; // no plants above the water around this spot
    bool findOpenWater(const CreatureContext& ctx, dvec3 around, double radius, double minDepth, u64 seed, dvec3 away, dvec3& water) const;
    // Nearest mud wallow (worldgen ground flags, D-C8) within radius; cached per 16-m home cell for the whole group.
    // Returns false while the search is still running (a slice of ~1.5 ms per call, one per frame).
    bool findMud(const CreatureContext& ctx, dvec3 around, double radius, bool& found, dvec3& mud);
    // Home entrance (HomeDef) around a point: nearest ground spot beside a `near` material, else in the open.
    bool findHome(const CreatureContext& ctx, int species, dvec3 around, u64 seed, Home& home) const;
    bool findLodge(const CreatureContext& ctx, int species, dvec3 around, u64 seed, Home& home) const;
    void updateHome(entt::registry& reg, const CreatureContext& ctx, entt::entity e);
    bool findSlide(const CreatureContext& ctx, dvec3 water, u64 seed, dvec3& top, dvec3& end) const;
    // Shared by ducks and swimmers.
    bool swimStep(const CreatureContext& ctx, const SpeciesDef& sp, const Creature& c, Transform& tr, double surf, dvec3 goal, float speed) const;
    bool waddleStep(const CreatureContext& ctx, const SpeciesDef& sp, const Creature& c, Transform& tr, Motion& m, dvec3 goal, float speed);
    bool pickSwimLeg(const CreatureContext& ctx, dvec3 center, dvec3 from, double radiusM, double minDepth, u64 seed, dvec3& target) const;
    bool pathClear(const CreatureContext& ctx, dvec3 a, dvec3 b) const;
    void beginSegment(Motion& m, dvec3 from, dvec3 to, float duration, float arcVoxels);

    void ensureNav(const CreatureContext& ctx);
    std::unique_ptr<vox::NavGrid> nav_;
    const MaterialRegistry* navMaterials_ = nullptr;
    int pathBudget_ = 0;
    int renderVariant(int species, int model); // registered (or registrable) variant to draw, -1 if none
    std::function<int(const VoxelModel&)> registerModel_;
    std::vector<std::vector<std::vector<MaterialId>>> paletteMaterials_; // species -> model -> palette index
    std::vector<std::vector<std::vector<int>>> partIds_;                // species -> model -> part (-1 none, -2 failed)
    int registeredParts_ = 0;
    bool rendererFull_ = false;

    CreatureConfig cfg_;
    std::vector<std::vector<CreatureModel>> models_;
    std::vector<std::vector<std::vector<int>>> modelBuckets_; // species -> (sex*3 + age) -> model indices
    std::vector<bool> trunk_, foliage_, flower_;             // by material id
    bool ledgesChecked_ = false;                             // `ledges` kinds checked against the generator (D-C44)
    struct BuildingLookup { // declared above
        std::atomic<bool> done{false};
        bool found = false;
        dvec3 anchor{0};
        double ms = 0;
    };
    std::unordered_map<u64, std::shared_ptr<BuildingLookup>> buildings_; // by species and 100-m cell
    u64 buildingSearches_ = 0, buildingsFound_ = 0, ledgeFlights_ = 0; // creature test (D-C44)
    double buildingMaxMs_ = 0;
    std::vector<bool> anthill_;                              // worldgen anthill materials (D-C38)
    std::vector<std::vector<bool>> homeNear_;                // species -> material id -> beside a home entrance
    std::vector<std::unordered_map<std::string, audio::EventId>> soundIds_;
    std::function<audio::EventId(const std::string&)> findSound_;
    std::unordered_set<std::string> missingSounds_;
    std::vector<SoundCount> soundCounts_;
    u64 seed_;
    float voxelSize_;
    size_t count_ = 0;
    // All creatures once per frame (D-C9): who is where, for predators, prey and later other relations.
    struct Neighbor {
        entt::entity e;
        u16 species;
        dvec3 pos;
        Motion::Mode mode;
        float speed;      // m/s
        float eyeHeight;  // m
        Age age;
        bool male, curled;
    };
    std::vector<Neighbor> neighbors_;
    // Warning calls (D-C12): animals in a `warn` action with alarm, collected once per frame.
    struct AlarmCall {
        entt::entity e;
        u16 species;
        dvec3 pos, danger; // level-0 voxels
        float range;       // m
    };
    std::vector<AlarmCall> calls_;
    int warnCalls_ = 0, warnHeard_ = 0;
    int departures_ = 0; // migrants that left (D-C24)
    int fishTaken_ = 0;  // fish caught out of schools (D-C25)
    int flowerVisits_ = 0, nestReturns_ = 0; // flower visitors (D-C27)
    int antLoads_ = 0;                        // ants (D-C38)
    int moleHills_ = 0, molePushes_ = 0, moleShows_ = 0, moleWalks_ = 0; // moles (D-C40)
    std::vector<bool> moleSoil_;              // by material id (D-C40)
    std::vector<std::pair<int, MoleHill>> leftHills_; // hills of moles that were caught: they stay (species, hill)
    u64 moundGroup_ = 0;                      // anthill of the group spawned last: its brood lives on the same mound
    dvec3 groupMound_{0};
    vec2 groupHill_{0}; // radius, height of a worldgen anthill (0: the prop)
    bool groupHasMound_ = false;
    int packKills_ = 0, brokeFree_ = 0;       // pack kills, big prey that broke free (D-C29)
    int songFlights_ = 0, songLandings_ = 0, nestVisits_ = 0; // D-C36
    float songTop_ = 0.0f;
    int hoverSpots_ = 0, hoverDrops_ = 0;     // D-C39
    int breaths_ = 0, seaLeaps_ = 0;          // surfacings and leaps of whales and dolphins (D-C30)
    int plunges_ = 0, plungeCatches_ = 0, seaFlights_ = 0; // D-C51
    int hauledOut_ = 0;
    int seaDives_ = 0;                                     // seals catching a fish under water (D-C54)                                    // seals out onto land from an orca or shark (D-C52)
    int seaRushes_ = 0, baitBalls_ = 0;       // sea hunters rushing a school or a seal, schools balling up (D-C47)
    // Open water (ducks) or nest (herons) of the group spawned last: families share it instead of searching once per chick.
    u64 waterGroup_ = 0;
    dvec3 groupWater_{0};
    bool groupInTree_ = false;
    // What a hunter leaves of its prey: draws scavengers, gone after a few minutes.
    struct Remains {
        dvec3 pos;
        float wait; // s the hunter still eats there
        float left; // s until it is gone (eaten faster)
    };
    std::vector<Remains> remains_;
    // Pack hunts (wolves, D-C29), one per group: the shared prey, the joint rush and the kill everyone eats at.
    struct PackHunt {
        entt::entity prey = entt::null;
        float seen = 1e9f;      // s since a member last saw the prey
        float stalk = 0;        // s since the hunt began (drivers wait for the flankers)
        bool rushing = false;
        dvec3 kill{0};
        float killAge = 1e9f;   // s since the kill
    };
    std::unordered_map<u64, PackHunt> packs_;
    PackHunt* packOf(const Creature& c) {
        const auto it = packs_.find(c.group);
        return it == packs_.end() ? nullptr : &it->second;
    }
    bool findLookout(const CreatureContext& ctx, dvec3 around, double radius, u64 seed, dvec3& spot) const;
    int remainsSeen_ = 0;       // most at once (statistics)
    double remainsEaten_ = 0;   // s of feeding by scavengers
    int mobbings_ = 0; // raptors driven off
    std::vector<entt::entity> caught_;
    std::vector<CatchCount> catchCounts_;
    HomeStats homeStats_;
    int leaps_ = 0, leapCatches_ = 0, sparFights_ = 0;
    void senseCreatures(entt::registry& reg, const CreatureContext& ctx, entt::entity e, float light);
    void catchPrey(entt::registry& reg, entt::entity hunter, entt::entity prey, const dvec3* at = nullptr); // at: where the hunter strikes (a fish of a school: the one closest to it)

    // Population bookkeeping: cells (and layer) filled around the player -> cell coords. Forgotten once the cell
    // is out of range, so it refills (deterministically) when the player returns.
    struct CellRecord {
        i64vec2 cell;
        int layer;
    };
    std::unordered_map<u64, CellRecord> cellRecords_;
    struct MudSpot {
        bool found = false, done = false, wet = false;
        dvec3 pos{0};
        double distance = 1e30, radius = 0; // best hit so far, next ring (the search is spread over frames)
    };
    std::unordered_map<u64, MudSpot> mudCache_;
    int mudSlices_ = 0; // slices of mud searches done this frame
    int mudSearches_ = 0;
    double mudSearchMs_ = 0;
    float smallRadius_ = 0; // largest spawnRadius of the small-animal layer (2)
    std::vector<i64vec2> pendingCells_;
    i64vec2 lastCenter_{INT64_MAX, INT64_MAX};
    float retryIn_ = 0;
};

} // namespace game::creatures
