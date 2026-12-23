#include "world/PortalScene.hpp"

#include "core/Profiler.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

namespace vox {

PortalScene::PortalScene(JobSystem& jobs, ChunkGpuSink& gpu) : jobs_(jobs), gpu_(gpu), slots_(SLOTS, 0) {}

PortalScene::~PortalScene() {
    clear();
    while (shared_->running.load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void PortalScene::clear() {
    shared_->epoch++; // jobs still queued return at once
    {
        std::lock_guard lock(shared_->mutex);
        shared_->done.clear();
    }
    queue_.clear();
    queueAt_ = 0;
    for (const u32 r : records_) gpu_.freeChunk(r);
    records_.clear();
    if (shown_) {
        // Before the freed records are used again: writes reach the GPU in order.
        std::fill(slots_.begin(), slots_.end(), 0u);
        gpu_.uploadPortalGrid(slots_);
    }
    shown_ = dirty_ = false;
    open_ = refused_ = 0;
    bricks_ = 0;
}

void PortalScene::show(const WorldGenerator& gen, dvec3 place, vec2 dir) {
    clear();
    const u32 epoch = shared_->epoch.load();
    const i64vec3 p = floorToVoxel(place);
    const i64 coarsest = static_cast<i64>(CHUNK_SIZE) << (FIRST_LEVEL + LEVELS - 1);
    origin_ = floorDiv(p, coarsest) * coarsest;
    placeRel_ = vec3(place - dvec3(origin_));
    std::fill(slots_.begin(), slots_.end(), World::SLOT_MISSING);
    shown_ = dirty_ = true;
    open_ = static_cast<int>(SLOTS);
    for (int i = 0; i < LEVELS; ++i) {
        const int l = FIRST_LEVEL + i;
        const double chunk = static_cast<double>(static_cast<i64>(CHUNK_SIZE) << l);
        // Nothing is seen behind the opening: most of the box lies in front of it, a little more above than below.
        const dvec3 middle = (place - dvec3(origin_)) / chunk + dvec3(dir.x * 0.36 * GRID.x, 0.08 * GRID.y, dir.y * 0.36 * GRID.z);
        boxMin_[i] = ivec3(glm::round(middle - dvec3(GRID) * 0.5));
        const i64vec3 first = origin_ / (static_cast<i64>(CHUNK_SIZE) << l) + i64vec3(boxMin_[i]);
        for (int z = 0; z < GRID.z; ++z)
            for (int y = 0; y < GRID.y; ++y)
                for (int x = 0; x < GRID.x; ++x) {
                    const i64vec3 key = first + i64vec3(x, y, z);
                    const size_t slot = LEVEL_SLOTS * static_cast<size_t>(i) + static_cast<size_t>(x + GRID.x * (y + GRID.y * z));
                    const double dist = glm::length((dvec3(key) + 0.5) * chunk - place);
                    // After the world around the player; coarse levels first, they fill the picture.
                    const float priority = 2000.0f + static_cast<float>(dist) / static_cast<float>(1 << (2 * i));
                    shared_->running++;
                    jobs_.submit(
                        priority,
                        [shared = shared_, &gen, epoch, l, key, slot] {
                            if (shared->epoch.load() == epoch) {
                                WorldGenerator::Result r = gen.generate(l, key);
                                std::lock_guard lock(shared->mutex);
                                shared->done.push_back({epoch, slot, std::move(r)});
                            }
                            shared->running--;
                        },
                        "Portalszene");
                }
    }
}

void PortalScene::update() {
    if (!shown_) return;
    VOX_PROFILE_SCOPE("Portalszene");
    if (queueAt_ == queue_.size()) {
        queue_.clear();
        queueAt_ = 0;
        std::lock_guard lock(shared_->mutex);
        queue_.swap(shared_->done);
    }
    // A small share of the frame time, so that a portal nearby does not make the game stutter.
    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    const auto budget = std::max<clock::duration>(std::chrono::microseconds(1500), std::min<clock::duration>((start - lastUpdate_) / 20, std::chrono::milliseconds(50)));
    lastUpdate_ = start;
    for (; queueAt_ < queue_.size() && clock::now() - start < budget; ++queueAt_) {
        Done& d = queue_[queueAt_];
        if (d.epoch != shared_->epoch.load()) continue;
        --open_;
        u32 value = d.result.uniform == AIR ? 0u : (World::SLOT_UNIFORM | d.result.uniform);
        if (d.result.chunk) {
            const int dense = d.result.chunk->denseBrickCount();
            const u32 record = gpu_.canSpare(static_cast<size_t>(dense)) ? gpu_.uploadChunk(*d.result.chunk) : ChunkGpuSink::INVALID;
            if (record == ChunkGpuSink::INVALID) {
                ++refused_;
                value = World::SLOT_MISSING;
            } else {
                records_.push_back(record);
                bricks_ += static_cast<size_t>(dense);
                value = record + 1;
            }
            d.result.chunk.reset();
        }
        slots_[d.slot] = value;
        dirty_ = true;
    }
    if (dirty_) gpu_.uploadPortalGrid(slots_);
    dirty_ = false;
}

} // namespace vox
