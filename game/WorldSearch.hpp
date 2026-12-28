#pragma once
// Search for the nearest place of a kind (D-T7): a surface biome, a micro-biome (patch, D-G4), a point of
// interest or a wonder under the earth (D-H17). Used by the full-screen map ("Suchen") and the console (`find`, `goto`), without GPU by `--find`.
//
// Square rings of 512-m tiles around the start, one job per tile: biomes sample the tile on an 8-m raster
// (WorldGenerator::sampleSurfaceGrid), points of interest query WorldGenerator::pointsOfInterest around the tile and
// keep those inside it. The search stops once no unsearched ring can hold a nearer point. The first visit of an area
// is dominated by its hydrology tiles (2 km, about 1.5 s each on one core), later searches there are fast.
#include "core/JobSystem.hpp"
#include "world/WorldGenerator.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace game {

using namespace vox;

struct SearchTarget {
    enum class Kind { Biome, MicroBiome, Poi, Wonder, SeaCave, Town, Ore, Chamber, Structure }; // Structure (D-T10): biome = structure index
    Kind kind = Kind::Biome;
    int biome = -1;      // Biome, MicroBiome: surface biome index; Wonder, SeaCave, Ore, Chamber: its kind
    std::string name;    // biome name or POI kind (console)
    std::string label;   // display name
    std::string parent;  // MicroBiome: label of the biome it belongs to
};

// Biomes (a biome includes its micro-biomes), then micro-biomes, then POI kinds, then structures (by id).
std::vector<SearchTarget> searchTargets(const WorldGenerator& gen);
// Case-insensitive: exact name or label first, then the first name or label that contains the query.
const SearchTarget* findSearchTarget(const std::vector<SearchTarget>& targets, const std::string& query);

class WorldSearch {
public:
    struct Result {
        bool found = false;
        dvec3 position{0.0};   // level-0 voxels: on the ground (or water surface), next to a POI
        double distanceM = 0;  // horizontal distance from the start
        std::string name;      // POI name (village name, ...), else the target label
    };

    explicit WorldSearch(JobSystem& jobs) : jobs_(jobs) {}
    ~WorldSearch() { cancel(); }
    WorldSearch(const WorldSearch&) = delete;
    WorldSearch& operator=(const WorldSearch&) = delete;

    // Starts a new search (a running one is cancelled). `from` in level-0 voxels.
    void start(const WorldGenerator& gen, const SearchTarget& target, dvec3 from, double maxRadiusM);
    // Main thread, every frame: advances the search. Returns true once, in the frame it finished.
    bool update();
    // Stops the search and waits until no job uses the generator any more.
    void cancel();
    bool running() const { return running_; }
    const Result& result() const { return result_; }
    const SearchTarget& target() const { return target_; }
    double searchedRadiusM() const { return searchedM_; }
    double maxRadiusM() const { return maxRadiusM_; }

    // Blocking search (console, command line).
    Result run(const WorldGenerator& gen, const SearchTarget& target, dvec3 from, double maxRadiusM);

private:
    struct Best {
        double d2 = 1e300;
        dvec3 pos{0.0};
        std::string name;
    };
    // Shared with the jobs; a cancelled search's jobs finish on their own copy.
    struct Shared {
        std::atomic<bool> cancelled{false};
        std::atomic<int> pending{0};
        std::mutex mutex;
        Best dry, any; // nearest sample on land / anywhere (biomes); POIs use `any`
    };
    void submitRing();
    void finish(const Best& best);

    JobSystem& jobs_;
    const WorldGenerator* gen_ = nullptr;
    std::shared_ptr<Shared> shared_;
    SearchTarget target_;
    std::vector<u8> match_; // per surface biome
    dvec3 from_{0.0};
    double maxRadiusM_ = 0, searchedM_ = 0;
    int ring_ = -1;
    bool planned_ = false; // portal shrines (D-G39): the plan of the planet knows the nearest, no rings needed
    i64 tileVox_ = 0, stepVox_ = 0, tileX_ = 0, tileZ_ = 0;
    int structureLevel_ = 1; // column level the structure search reads (0 for small ground cover)
    bool running_ = false;
    Result result_;
};

} // namespace game
