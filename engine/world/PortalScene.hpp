#pragma once
// The place behind an open portal as voxels (D-R26): a small fixed set of nested boxes of chunks in front of the target
// shrine, from FIRST_LEVEL on. Unlike World it never moves: chunks are generated once in the background (nearest first)
// and share the record and brick buffers of the world on the GPU; the slots live in an own part of the grid buffer.
// Behind the last box the height field of FarView goes on.
#include "core/JobSystem.hpp"
#include "world/World.hpp"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <vector>

namespace vox {

class PortalScene {
public:
    static constexpr int FIRST_LEVEL = 0, LEVELS = 6; // must match portalscene.glsl
    static constexpr ivec3 GRID{12, 8, 12};
    static constexpr size_t LEVEL_SLOTS = static_cast<size_t>(GRID.x) * GRID.y * GRID.z;
    static constexpr size_t SLOTS = LEVEL_SLOTS * LEVELS;

    PortalScene(JobSystem& jobs, ChunkGpuSink& gpu);
    ~PortalScene(); // waits for its jobs (they read the generator)

    // Shows the surroundings of `place` (level-0 voxels) as seen along `dir` (x/z, unit). Drops what was shown before.
    void show(const WorldGenerator& gen, dvec3 place, vec2 dir);
    void clear();
    void update(); // once per frame: hands finished chunks to the GPU

    bool shown() const { return shown_; }
    bool settled() const { return !shown_ || open_ == 0; }
    i64vec3 origin() const { return origin_; } // aligned to the coarsest chunk
    vec3 placeRel() const { return placeRel_; } // the place relative to origin(), level-0 voxels
    ivec3 boxMin(int i) const { return boxMin_[i]; } // chunks of level FIRST_LEVEL + i, relative to origin()

    struct Stats {
        int chunks = 0, open = 0, refused = 0; // all, not generated yet, without GPU memory
        size_t bricks = 0;
    };
    Stats stats() const { return {shown_ ? static_cast<int>(SLOTS) : 0, open_, refused_, bricks_}; }

private:
    struct Done {
        u32 epoch;
        size_t slot;
        WorldGenerator::Result result;
    };
    // Shared with the jobs, which may outlive a change of the target.
    struct Shared {
        std::atomic<u32> epoch{0};
        std::atomic<int> running{0};
        std::mutex mutex;
        std::vector<Done> done;
    };
    JobSystem& jobs_;
    ChunkGpuSink& gpu_;
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    std::vector<Done> queue_; // generated, not uploaded yet
    size_t queueAt_ = 0;
    std::vector<u32> slots_, records_;
    i64vec3 origin_{0};
    vec3 placeRel_{0.0f};
    ivec3 boxMin_[LEVELS]{};
    bool shown_ = false, dirty_ = false;
    int open_ = 0, refused_ = 0;
    size_t bricks_ = 0;
    std::chrono::steady_clock::time_point lastUpdate_ = std::chrono::steady_clock::now();
};

} // namespace vox
