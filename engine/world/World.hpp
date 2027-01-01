#pragma once
// World = streaming chunk manager.
//
// The world is unbounded in all three axes (cubic chunks, 64-bit coordinates).
// Around the camera we keep N nested "clipmap" levels. Level l has voxels 2^l times
// larger than level 0 and a fixed grid of G = (gx, gy, gz) chunks, so every level costs
// the same memory while covering twice the distance of the previous one.
//
// When the camera moves `hysteresis` chunks, a level switches to a new box at once. Chunks that are not
// generated yet are marked SLOT_MISSING; the renderer shows the next coarser level there until they arrive
// (nearest first), so the fine level never lags behind a moving camera. Chunks outside the box are evicted,
// except chunks the player modified, which stay in memory (and later on disk).
#include "core/JobSystem.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/WorldGenerator.hpp"
#include "world/Frost.hpp"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vox {

struct WorldSettings {
    int levels = 6;
    ivec3 grid{32, 16, 32};
    int hysteresis = 2; // chunks the camera may drift before a level re-centers
};

// GPU side of the world, implemented by the renderer.
class ChunkGpuSink {
public:
    static constexpr u32 INVALID = 0xFFFFFFFFu;
    virtual ~ChunkGpuSink() = default;
    virtual u32 uploadChunk(const Chunk& chunk) = 0; // record index or INVALID if out of memory
    virtual void freeChunk(u32 record) = 0;
    // `boxMin`: min chunk of the committed box these slots describe. The renderer must only use a box together
    // with the grid contents that belong to it (uploads can lag behind by frames).
    virtual void uploadGrid(int level, const std::vector<u32>& slots, i64vec3 boxMin) = 0;
    // Slots of the place behind a portal (PortalScene, D-R26), behind those of the levels.
    virtual void uploadPortalGrid(const std::vector<u32>&) {}
    // Room for so many bricks beyond what the world around the player may still need.
    virtual bool canSpare(size_t) const { return true; }
};

struct I64Vec3Hash {
    size_t operator()(const i64vec3& v) const noexcept { return static_cast<size_t>(hash3(v.x, v.y, v.z, 0)); }
};

struct RayHit {
    i64vec3 voxel;
    ivec3 normal;
    double distance;
    MaterialId material;
};

class World {
public:
    static constexpr u32 SLOT_UNIFORM = 0x80000000u;
    // Chunk that is not generated yet or could not get GPU memory. The ray marcher continues such rays in the
    // next coarser level instead of treating the chunk as air (which showed up as holes while moving).
    static constexpr u32 SLOT_MISSING = 0x7FFFFFFFu;

    World(const WorldSettings& settings, const WorldGenerator& generator, const MaterialRegistry& materials,
          JobSystem& jobs, ChunkGpuSink& gpu);
    ~World();

    void update(dvec3 camera); // camera in level-0 voxel coordinates
    // Starts the hydrology tiles a camera there will need, side by side (D-G60). update() does it; call it before asking the
    // generator about a far place, which else builds them one after the other on the calling thread.
    void prepareGround(dvec3 camera);

    struct LevelView {
        i64vec3 gridMin{0}; // min chunk coord of the committed grid (in this level's chunk units)
        bool committed = false;
    };
    LevelView levelView(int level) const;
    const WorldSettings& settings() const { return settings_; }

    MaterialId voxel(i64vec3 p, bool* loaded = nullptr) const;
    // Level-0 chunk for fast traversal (audio rays): returns the chunk or null; `uniform` is set for uniform chunks,
    // `loaded` false if the chunk is not generated yet. Main thread only, valid until the next update().
    const Chunk* chunk0(i64vec3 key, MaterialId& uniform, bool& loaded) const;
    bool isSolid(i64vec3 p) const;
    // Ice on open water (D-W25): the surface of water that is frozen thick enough carries bodies. `blocks` is the
    // collision test (solid voxels, with `ice` also ice), `isIce` tells whether a voxel is such a surface.
    void setFrost(const FrostProfile& f) {
        frost_ = f;
        hasIce_ = std::any_of(std::begin(f.ice), std::end(f.ice), [&](float v) { return v >= f.carry; }) || f.sea.any(3000.0);
    }
    // Ice (m) on water of a material at a height (level-0 voxels), also where it does not carry yet.
    float iceThickness(MaterialId m, double y) const {
        return frost_.iceOn(materials_.flags(m), static_cast<float>(y * generator_.voxelSize()));
    }
    const FrostProfile& frost() const { return frost_; }
    bool hasIce() const { return hasIce_; } // any altitude with ice that carries
    bool isIce(i64vec3 p, MaterialId m) const;
    bool blocks(i64vec3 p, bool ice = true) const;
    // Foliage that bodies push through (D-R32): leaves of bushes and low branches, with ground at most BRUSH_HEIGHT m
    // below them. Higher up crowns stay solid, as do trunks and stems.
    static constexpr float BRUSH_HEIGHT = 2.0f;
    bool isBrush(i64vec3 p, MaterialId m) const;
    // Share (0..1) of a box (level-0 voxels) filled with it, from a few samples.
    float brushShare(dvec3 min, dvec3 max) const;
    bool isLoadedAround(dvec3 p) const;
    std::optional<RayHit> raycast(dvec3 origin, dvec3 dir, double maxDistance) const;
    // The generator's dunes have moved (D-G51, WorldGenerator::setSandShift): makes the loaded chunks that show it again in
    // the background, near ones first. The old ones stay until the new ones are there. Coarse levels follow in larger steps.
    void sandMoved();
    // Dunes have wandered through here since the start: bodies may find themselves in sand (CharacterController).
    bool sandMoves() const { return sandMoves_; }
    bool stormMoves() const { return stormMoves_; } // trees have fallen (D-W58)
    bool sandSettled() const; // every chunk shows the dunes and the water as they are
    // The rivers have risen or fallen (D-W51, WorldGenerator::setWaterStage): likewise.
    void waterMoved();
    // A storm has thrown trees (D-W58, WorldGenerator::setStorm): these chunks of a level show it again.
    void remake(int level, const std::vector<i64vec3>& keys, u32 storm);
    bool stormSettled(const i64vec3& lo, const i64vec3& hi) const; // every loaded chunk of this box (voxels) shows them (D-W61)
    // Sphere edit in level-0 voxels. `material == AIR` digs, anything else builds.
    void editSphere(dvec3 center, float radius, MaterialId material);

    struct Stats {
        size_t chunks[MAX_LEVELS] = {};
        size_t pendingJobs = 0;     // jobs of the job system (all kinds) plus chunks waiting to be submitted
        size_t queuedChunks = 0;    // chunks of the boxes waiting to be submitted (World keeps them, D-T11)
        size_t chunkJobs = 0;       // chunk jobs submitted and not finished
        size_t gpuChunks = 0;
        size_t modifiedChunks = 0;
        size_t staleChunks = 0;   // shown, but older than the dunes (D-G51)
        size_t waitingForGpu = 0; // chunks without GPU memory (drawn from a coarser level until a retry succeeds)
        int committedLevels = 0;
        int syncedLevels = 0;       // committed box == target box (nothing left to load for the current camera)
        u64 chunksGenerated = 0;    // total since the world was created
    };
    Stats stats() const;
    // GPU memory the committed boxes need: chunk records (non-uniform chunks) and dense bricks, per level.
    struct Demand {
        size_t records[MAX_LEVELS] = {};
        size_t bricks[MAX_LEVELS] = {};
        size_t missing = 0; // chunks shown from a coarser level because they have no GPU memory
    };
    Demand gpuDemand() const;
    // Diagnostics: chunks of `level` inside the ellipsoid (radii in level-0 voxels, around `camera`) that are not
    // drawn at this level yet (not generated or no GPU memory). `nearFraction` counts only the inner part.
    size_t notShownInRegion(int level, dvec3 camera, double radiusXZ, double radiusY, double nearFraction = 1.0) const;

    // Debug view of one level-0 voxel in LOD level `level` (inspector): the chunk containing it and its state.
    struct ChunkDebug {
        i64vec3 chunk{0};        // chunk coords in this level's chunk units
        ivec3 brick{0};          // brick inside the chunk (0..3)
        bool inBox = false;      // inside the level's committed box
        bool loaded = false;     // generated and in memory
        bool uniform = false;    // whole chunk is one material (no voxel data)
        MaterialId uniformMaterial = AIR;
        int denseBricks = 0;     // bricks with voxel data
        bool brickDense = false; // the brick of this voxel has voxel data
        u32 slot = 0;            // grid slot value as uploaded (0 empty, SLOT_UNIFORM|mat, SLOT_MISSING, record + 1)
        bool modified = false;   // level 0: edited by the player
    };
    ChunkDebug chunkDebug(int level, i64vec3 voxel) const;

    // CPU memory of the loaded chunks (iterates all chunks: call a few times per second at most).
    struct MemoryStats {
        size_t entries[MAX_LEVELS] = {};     // loaded or pending chunk slots
        size_t denseChunks[MAX_LEVELS] = {}; // chunks with voxel data (not uniform)
        size_t denseBricks[MAX_LEVELS] = {};
        size_t modifiedChunks = 0;
        double cpuMB = 0;                    // chunk objects + dense bricks
    };
    MemoryStats memoryStats() const;

    // Player edits (modified level-0 chunks), e.g. to carry them over when the world is rebuilt.
    struct Modified {
        std::shared_ptr<Chunk> chunk;
        // In the dunes (D-G51): the chunk as the generator made it, so that the player's work stays while the sand moves.
        std::shared_ptr<const Chunk> base; // null: uniform
        MaterialId baseUniform = AIR;
        float sandShift = 0.0f, sandGap = -1.0f; // as in Entry
        WaterState water;
        bool waterMoves = false, seaMoves = false;
        u32 storm = 0;
        bool known = false; // `base` and what follows are set
    };
    using ModifiedChunks = std::unordered_map<i64vec3, Modified, I64Vec3Hash>;
    const ModifiedChunks& modifiedChunks() const { return modified_; }
    void restoreModified(ModifiedChunks chunks) { modified_ = std::move(chunks); } // before the first update()
    // Waits until no generation job of this world runs (no new ones start without update()).
    void waitIdle() const;

private:
    struct Entry {
        bool ready = false;
        std::shared_ptr<Chunk> chunk; // null => uniform
        MaterialId uniform = AIR;
        u32 gpu = ChunkGpuSink::INVALID;
        bool retryQueued = false; // in Level::gpuRetry
        bool submitted = false;   // a generation job runs or waits in the job system
        bool stale = false;       // to be made again: the dunes have moved (D-G51)
        float sandShift = 0.0f, sandGap = -1.0f; // see WorldGenerator::Result
        WaterState water; // D-W51, likewise
        bool waterMoves = false, seaMoves = false;
        u32 storm = 0, stormNeeded = 0; // version of the storm damage it shows, and the oldest that is right here (D-W58)
    };
    // Chunk to generate, nearest first (D-T11). Entries can go stale (box moved, chunk evicted): checked on pop.
    struct Queued {
        float priority;
        i64vec3 key;
    };
    struct Level {
        std::unordered_map<i64vec3, Entry, I64Vec3Hash> chunks;
        i64vec3 committedMin{0}, targetMin{0};
        bool hasCommitted = false, hasTarget = false;
        int missing = 0;
        std::vector<u32> slots;
        std::vector<i64vec3> gpuRetry; // chunks whose upload failed (GPU memory full), retried every update
        bool gridDirty = false;
        std::vector<Queued> queue; // sorted by priority, highest value first (popped from the back)
    };
    struct Completed {
        int level;
        i64vec3 key;
        WorldGenerator::Result result;
    };

    bool inBox(const i64vec3& key, const i64vec3& min) const;
    void setTarget(int level, i64vec3 min, dvec3 camera);
    void commit(int level);
    void dispatch();
    void submitChunk(int level, const i64vec3& key, float priority);
    bool ensureGpu(int level, const i64vec3& key, Entry& e);
    void retryUploads();
    void releaseGpu(Entry& e);
    u32 slotValue(const Entry& e) const;
    size_t slotIndex(const i64vec3& key) const;
    void refreshEntry(int level, const i64vec3& key, Entry& e);
    bool behindSand(int level, const Entry& e) const;
    bool behindWater(int level, i64 y, const Entry& e) const; // y: of its key
    bool behind(int level, const i64vec3& key, const Entry& e) const { return behindSand(level, e) || behindWater(level, key.y, e) || e.storm < e.stormNeeded; }
    void queueStale(int level, dvec3 camera);
    void keepEdits(const i64vec3& key, Entry& e, std::shared_ptr<Chunk> fresh, MaterialId uniform);
    void applyModifications(int level, const i64vec3& key, Entry& e);
    void downsampleInto(Chunk& coarse, int level, const i64vec3& coarseKey, const i64vec3& key0, const Chunk& fine);

    WorldSettings settings_;
    const WorldGenerator& generator_;
    const MaterialRegistry& materials_;
    bool hasIce_ = false;
    FrostProfile frost_; // ice on open water (D-W25)
    JobSystem& jobs_;
    ChunkGpuSink& gpu_;
    std::vector<Level> levels_;
    ModifiedChunks modified_; // level-0 chunks

    std::mutex completedMutex_;
    std::vector<Completed> completed_;
    size_t gpuChunks_ = 0;
    dvec3 camera_{0.0};
    dvec2 preparedAt_{1e300}; // where prepareGround looked last
    std::mutex groundMutex_;  // the two below
    std::vector<std::pair<i64, i64>> groundQueued_; // tiles whose job has not begun
    dvec3 groundWanted_{0.0}; // x, z: middle, y: half size of the square whose tiles are still of use; < 0 = none, the world ends
    bool sandMoves_ = false, waterMoves_ = false, stormMoves_ = false;
    u64 chunksGenerated_ = 0;
    size_t lastCompleted_ = 0; // chunks finished in the last update (sizes the submit budget)
    std::shared_ptr<std::atomic<int>> inFlight_ = std::make_shared<std::atomic<int>>(0);
};

} // namespace vox
