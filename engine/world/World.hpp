#pragma once
// World = streaming chunk manager.
//
// The world is unbounded in all three axes (cubic chunks, 64-bit coordinates).
// Around the camera we keep N nested "clipmap" levels. Level l has voxels 2^l times
// larger than level 0 and a fixed grid of G = (gx, gy, gz) chunks, so every level costs
// the same memory while covering twice the distance of the previous one.
//
// When the camera moves, a level gets a new target box. Missing chunks are generated on
// worker threads; the level switches ("commits") to the new box only when all of them are
// ready, so the renderer never sees holes. Chunks outside every box are evicted, except
// chunks the player modified, which stay in memory (and later on disk).
#include "core/JobSystem.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/WorldGenerator.hpp"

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
    virtual void uploadGrid(int level, const std::vector<u32>& slots) = 0;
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

    World(const WorldSettings& settings, const WorldGenerator& generator, const MaterialRegistry& materials,
          JobSystem& jobs, ChunkGpuSink& gpu);
    ~World();

    void update(dvec3 camera); // camera in level-0 voxel coordinates

    struct LevelView {
        i64vec3 gridMin{0}; // min chunk coord of the committed grid (in this level's chunk units)
        bool committed = false;
    };
    LevelView levelView(int level) const;
    const WorldSettings& settings() const { return settings_; }

    MaterialId voxel(i64vec3 p, bool* loaded = nullptr) const;
    bool isSolid(i64vec3 p) const;
    bool isLoadedAround(dvec3 p) const;
    std::optional<RayHit> raycast(dvec3 origin, dvec3 dir, double maxDistance) const;
    // Sphere edit in level-0 voxels. `material == AIR` digs, anything else builds.
    void editSphere(dvec3 center, float radius, MaterialId material);

    struct Stats {
        size_t chunks[MAX_LEVELS] = {};
        size_t pendingJobs = 0;
        size_t gpuChunks = 0;
        size_t modifiedChunks = 0;
        int committedLevels = 0;
    };
    Stats stats() const;

private:
    struct Entry {
        bool ready = false;
        std::shared_ptr<Chunk> chunk; // null => uniform
        MaterialId uniform = AIR;
        u32 gpu = ChunkGpuSink::INVALID;
    };
    struct Level {
        std::unordered_map<i64vec3, Entry, I64Vec3Hash> chunks;
        i64vec3 committedMin{0}, targetMin{0};
        bool hasCommitted = false, hasTarget = false;
        int missing = 0;
        std::vector<u32> slots;
    };
    struct Completed {
        int level;
        i64vec3 key;
        WorldGenerator::Result result;
    };

    bool inBox(const i64vec3& key, const i64vec3& min) const;
    void setTarget(int level, i64vec3 min, dvec3 camera);
    void commit(int level);
    void ensureGpu(Entry& e);
    void releaseGpu(Entry& e);
    u32 slotValue(const Entry& e) const;
    size_t slotIndex(const i64vec3& key) const;
    void refreshEntry(int level, const i64vec3& key, Entry& e);
    void applyModifications(int level, const i64vec3& key, Entry& e);
    void downsampleInto(Chunk& coarse, int level, const i64vec3& coarseKey, const i64vec3& key0, const Chunk& fine);

    WorldSettings settings_;
    const WorldGenerator& generator_;
    const MaterialRegistry& materials_;
    JobSystem& jobs_;
    ChunkGpuSink& gpu_;
    std::vector<Level> levels_;
    std::unordered_map<i64vec3, std::shared_ptr<Chunk>, I64Vec3Hash> modified_; // level-0 chunks

    std::mutex completedMutex_;
    std::vector<Completed> completed_;
    size_t gpuChunks_ = 0;
    std::shared_ptr<std::atomic<int>> inFlight_ = std::make_shared<std::atomic<int>>(0);
};

} // namespace vox
