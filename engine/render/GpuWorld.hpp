#pragma once
// GPU mirror of the world, read by the ray marcher.
//
//   grid buffer:    levels * G^3 slots (u32). 0 = empty, 0x80000000|mat = uniform chunk,
//                   otherwise chunk record index + 1. Slots are addressed toroidally.
//   record buffer:  64 u32 per chunk, one per 8^3 brick, same encoding as slots but
//                   pointing into the brick pool.
//   brick buffer:   512 u16 materials per dense brick.
//   material buffer: GpuMaterial per material id.
//
// All writes go through a per-frame staging buffer and are recorded as copy regions
// at the start of the frame, before the ray marching dispatch. Each grid upload carries the
// box it describes; gridBox() reports the box whose grid is on the GPU after this frame's
// copies, so the shader never reads a new box from an old (toroidally shifted) grid.
#include "render/VulkanContext.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"

#include <array>
#include <vector>

namespace vox {

class GpuWorld : public ChunkGpuSink {
public:
    static constexpr int FRAMES = 2;

    void init(VulkanContext& vk, const WorldSettings& settings, size_t brickBudgetMB, u32 recordCapacity,
              size_t stagingMB, const std::vector<GpuMaterial>& materials);
    void shutdown();

    u32 uploadChunk(const Chunk& chunk) override;
    void freeChunk(u32 record) override;
    void uploadGrid(int level, const std::vector<u32>& slots, i64vec3 boxMin) override;

    // Copies as much pending data as fits into this frame's staging buffer (call after the frame's fence).
    void stageUploads(int frame);
    // Records the copies staged for this frame.
    void recordUploads(VkCommandBuffer cmd, int frame);

    struct GridBox {
        i64vec3 min{0};
        bool valid = false;
    };
    // Box of the grid that the GPU sees once this frame's staged copies ran.
    GridBox gridBox(int level) const { return gridBoxes_[level]; }

    const Buffer& gridBuffer() const { return grid_; }
    const Buffer& recordBuffer() const { return records_; }
    const Buffer& brickBuffer() const { return bricks_; }
    const Buffer& materialBuffer() const { return materials_; }

    struct Stats {
        u32 bricksUsed, bricksCapacity, recordsUsed, recordsCapacity;
        size_t pendingBytes;
        bool outOfMemory;
    };
    Stats stats() const;

private:
    enum Target { GRID, RECORDS, BRICKS };
    struct Op {
        Target target;
        VkDeviceSize dstOffset;
        size_t srcOffset;
        size_t size;
        int level = -1; // GRID only
        i64vec3 boxMin{0};
    };
    // Copies whose destinations do not overlap; groups are separated by barriers.
    struct CopyGroup {
        std::array<std::vector<VkBufferCopy>, 3> regions;
    };
    void push(Target t, VkDeviceSize dstOffset, const void* data, size_t size);

    VulkanContext* vk_ = nullptr;
    WorldSettings settings_;
    Buffer grid_, records_, bricks_, materials_;
    std::array<Buffer, FRAMES> staging_;
    size_t stagingSize_ = 0;
    u32 brickCapacity_ = 0, recordCapacity_ = 0;
    std::vector<u32> freeBricks_, freeRecords_;
    std::vector<u32> recordBricks_; // recordCapacity * 64 brick indices (or INVALID)
    std::vector<u8> pendingData_;
    std::vector<Op> pendingOps_;
    std::array<std::vector<CopyGroup>, FRAMES> staged_;
    std::array<GridBox, MAX_LEVELS> gridBoxes_{};
    bool outOfMemory_ = false;
};

} // namespace vox
