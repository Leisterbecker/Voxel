#pragma once
// GPU mirror of the world, read by the ray marcher.
//
//   grid buffer:    levels * G^3 slots (u32). 0 = empty, 0x80000000|mat = uniform chunk,
//                   otherwise chunk record index + 1. Slots are addressed toroidally.
//   record buffer:  64 u32 per chunk, one per 8^3 brick, same encoding as slots but
//                   pointing into the brick pool.
//   occupancy:      2 u32 per dense brick (one bit per 2^3 cell, 4^3 cells), so rays skip empty cells;
//                   a separate buffer keeps bricks at exactly 1 KiB (pools then fill the per-buffer limit).
//   brick pools:    512 u16 materials per dense brick, split over up to MAX_BRICK_POOLS buffers of
//                   2^brickPoolShift bricks each (GPUs limit the size of one storage buffer:
//                   lavapipe 128 MB, many others 2-4 GB).
//   material buffer: GpuMaterial per material id.
//
// Emissive voxels of the level-0 chunks are also collected as boxes (one per material and connected group of
// bricks in a chunk); the Renderer samples the ones near the camera directly (next event estimation, D-R2).
//
// All writes go through a per-frame staging buffer and are recorded as copy regions
// at the start of the frame, before the ray marching dispatch. Each grid upload carries the
// box it describes; gridBox() reports the box whose grid is on the GPU after this frame's
// copies, so the shader never reads a new box from an old (toroidally shifted) grid.
#include "render/VulkanContext.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"

#include <array>
#include <memory>
#include <vector>

namespace vox {

class GpuWorld : public ChunkGpuSink {
public:
    static constexpr int FRAMES = 2;
    static constexpr int MAX_BRICK_POOLS = 16; // must match shaders/common.glsl
    static constexpr size_t GPU_BRICK_BYTES = sizeof(Brick);
    // Flag on dense brick entries in the record buffer: the brick holds plants that bend in the wind (D-R4).
    static constexpr u32 BRICK_SWAY = 0x40000000u; // must match shaders/common.glsl
    // In flagged bricks a voxel word is material (low 12 bits) | sway voxels below it (top 4 bits); bricks with larger
    // material ids are not flagged.
    static constexpr u32 SWAY_MATERIAL_MASK = 0xFFFu; // 1 KiB, must match BRICK_WORDS in common.glsl

    void init(VulkanContext& vk, const WorldSettings& settings, size_t brickBudgetMB, u32 recordCapacity,
              size_t stagingMB, const std::vector<GpuMaterial>& materials);
    void shutdown();
    // Replaces the material table (same count). The GPU must be idle.
    void updateMaterials(const std::vector<GpuMaterial>& materials);
    // Emission of one material from the next frame on (glow that changes with the time of day, D-W33). Only for
    // materials that glow in the table already (> 0): their light boxes are known.
    void setGlow(u32 material, float emission);

    u32 uploadChunk(const Chunk& chunk) override;
    void freeChunk(u32 record) override;
    void uploadGrid(int level, const std::vector<u32>& slots, i64vec3 boxMin) override;
    void uploadPortalGrid(const std::vector<u32>& slots) override;
    bool canSpare(size_t bricks) const override {
        return freeBricks_.size() > bricks + brickCapacity_ / 10 && freeRecords_.size() > recordCapacity_ / 10;
    }
    u32 portalSlots() const { return portalSlots_; } // where they start in the grid buffer

    // Copies as much pending data as fits into this frame's staging buffer (call after the frame's fence).
    void stageUploads(int frame);
    // Records the copies staged for this frame.
    void recordUploads(VkCommandBuffer cmd, int frame);

    struct GridBox {
        i64vec3 min{0};
        bool valid = false;
        i64 topChunkY = 0; // one above the highest chunk row holding anything but air (level chunk coords)
    };
    // Box of the grid that the GPU sees once this frame's staged copies ran.
    GridBox gridBox(int level) const { return gridBoxes_[level]; }

    const Buffer& gridBuffer() const { return grid_; }
    const Buffer& recordBuffer() const { return records_; }
    // Brick pool i (i < brickPoolCount(); the shader binds MAX_BRICK_POOLS, unused ones alias pool 0).
    const Buffer& brickPool(int i) const { return brickPools_[i]; }
    const Buffer& occupancyBuffer() const { return occupancy_; }
    // Per brick: cells holding plant voxels that can bend (2+ swaying voxels below them); valid for BRICK_SWAY bricks.
    const Buffer& swayOccupancyBuffer() const { return swayOccupancy_; }
    int brickPoolCount() const { return static_cast<int>(brickPools_.size()); }
    u32 brickPoolShift() const { return brickPoolShift_; }
    const Buffer& materialBuffer() const { return materials_; }
    const std::vector<GpuMaterial>& materialTable() const { return materialTable_; }

    // Box of emissive voxels of one material in a chunk of `level` (absolute level-0 voxels, max exclusive, aligned to
    // that level's voxels). Only voxels of `material` inside the box emit; the box may also hold other voxels or air.
    struct LightBox {
        i64vec3 min, max;
        MaterialId material;
        int level;
    };
    // Lights the GPU sees once this frame's staged copies ran: those of level 0 and, per coarser level, those lying
    // completely outside the next finer level's box (inside it the finer level shows them, D-R8).
    std::vector<LightBox> lights() const;
    u64 lightsVersion() const { return lightsVersion_; } // changes with the lights

    struct Stats {
        u32 bricksUsed, bricksCapacity, recordsUsed, recordsCapacity;
        size_t pendingBytes;
        bool outOfMemory;
        size_t uploadedLastFrame; // bytes copied in the last recorded frame
    };
    Stats stats() const;

private:
    // Upload targets: GRID, RECORDS, OCCUPANCY, SWAY_OCCUPANCY, then one per brick pool (BRICKS + pool index).
    enum Target : int { GRID = 0, RECORDS = 1, OCCUPANCY = 2, SWAY_OCCUPANCY = 3, BRICKS = 4 };
    static constexpr int TARGET_COUNT = BRICKS + MAX_BRICK_POOLS;
    struct Op {
        int target;
        VkDeviceSize dstOffset;
        size_t srcOffset;
        size_t size;
        int level = -1; // GRID only
        i64vec3 boxMin{0};
        i64 topChunkY = 0;
        std::shared_ptr<const std::vector<LightBox>> lights; // GRID only: emissive boxes of that level
    };
    // Copies whose destinations do not overlap; groups are separated by barriers.
    struct CopyGroup {
        std::array<std::vector<VkBufferCopy>, TARGET_COUNT> regions;
    };
    void push(int target, VkDeviceSize dstOffset, const void* data, size_t size);

    VulkanContext* vk_ = nullptr;
    WorldSettings settings_;
    Buffer grid_, records_, materials_;
    std::vector<Buffer> brickPools_;
    Buffer occupancy_, swayOccupancy_;
    u32 brickPoolShift_ = 0;
    u32 portalSlots_ = 0;
    std::array<Buffer, FRAMES> staging_;
    size_t stagingSize_ = 0;
    u32 brickCapacity_ = 0, recordCapacity_ = 0;
    std::vector<u32> freeBricks_, freeRecords_;
    std::vector<u32> recordBricks_; // recordCapacity * 64 brick indices (or INVALID)
    std::vector<u8> pendingData_;
    std::vector<Op> pendingOps_;
    std::array<std::vector<CopyGroup>, FRAMES> staged_;
    std::array<GridBox, MAX_LEVELS> gridBoxes_{};
    // Emissive boxes per chunk record (chunk-local voxels, max exclusive) and per material.
    struct LocalLight {
        std::array<u8, 3> min, max;
        MaterialId material;
    };
    std::vector<std::vector<LocalLight>> recordLights_;
    std::vector<u8> emissive_; // per material id: 1 if it glows
    std::vector<u8> sway_;     // per material id: 1 if it bends in the wind
    std::vector<GpuMaterial> materialTable_;
    std::vector<u32> glowChanged_; // materials whose emission recordUploads() writes to the GPU
    std::array<std::shared_ptr<const std::vector<LightBox>>, MAX_LEVELS> levelLights_{}; // per level, as on the GPU
    u64 lightsVersion_ = 1;
    bool outOfMemory_ = false;
    size_t uploadedLastFrame_ = 0;
};

} // namespace vox
