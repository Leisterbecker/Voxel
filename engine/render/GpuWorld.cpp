#include "render/GpuWorld.hpp"

#include "core/Log.hpp"
#include "world/PortalScene.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_set>
#include <stdexcept>

namespace vox {

void GpuWorld::init(VulkanContext& vk, const WorldSettings& settings, size_t brickBudgetMB, u32 recordCapacity,
                    size_t stagingMB, const std::vector<GpuMaterial>& materials) {
    vk_ = &vk;
    settings_ = settings;
    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    portalSlots_ = static_cast<u32>(settings.grid.x * settings.grid.y * settings.grid.z * settings.levels);
    const size_t slots = portalSlots_ + PortalScene::SLOTS; // the place behind a portal comes last (D-R26)
    grid_ = vk.createBuffer(slots * 4, usage, false, "world.grid");

    recordCapacity_ = recordCapacity;
    records_ = vk.createBuffer(static_cast<VkDeviceSize>(recordCapacity_) * BRICKS_PER_CHUNK * 4, usage, false, "world.records");
    // Brick pools: the largest power-of-two brick count one storage buffer may hold (at most 1 GiB), as many
    // buffers as the budget needs (up to MAX_BRICK_POOLS).
    const VkDeviceSize maxRange = std::min<VkDeviceSize>(vk.properties.limits.maxStorageBufferRange, VkDeviceSize(1) << 30);
    brickPoolShift_ = 0;
    while ((VkDeviceSize(GPU_BRICK_BYTES) << (brickPoolShift_ + 1)) <= maxRange) brickPoolShift_++;
    const VkDeviceSize poolBricks = VkDeviceSize(1) << brickPoolShift_;
    VkDeviceSize budgetBricks = static_cast<VkDeviceSize>(brickBudgetMB) * 1024 * 1024 / GPU_BRICK_BYTES;
    if (budgetBricks > poolBricks * MAX_BRICK_POOLS) {
        log::warn("Brick budget {} MB exceeds {} pools of {} MB, clamping", brickBudgetMB, MAX_BRICK_POOLS,
                  poolBricks * GPU_BRICK_BYTES / 1048576);
        budgetBricks = poolBricks * MAX_BRICK_POOLS;
    }
    brickCapacity_ = static_cast<u32>(budgetBricks);
    occupancy_ = vk.createBuffer(std::max<VkDeviceSize>(budgetBricks, 1) * 8, usage, false, "world.occupancy");
    swayOccupancy_ = vk.createBuffer(std::max<VkDeviceSize>(budgetBricks, 1) * 8, usage, false, "world.swayOccupancy");
    for (VkDeviceSize first = 0; first < budgetBricks; first += poolBricks) {
        const VkDeviceSize count = std::min(poolBricks, budgetBricks - first);
        brickPools_.push_back(vk.createBuffer(count * GPU_BRICK_BYTES, usage, false, "world.bricks"));
    }

    stagingSize_ = stagingMB * 1024 * 1024;
    for (int i = 0; i < FRAMES; ++i)
        staging_[i] = vk.createBuffer(stagingSize_, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, "world.staging");

    freeRecords_.reserve(recordCapacity_);
    for (u32 i = recordCapacity_; i-- > 0;) freeRecords_.push_back(i);
    freeBricks_.reserve(brickCapacity_);
    for (u32 i = brickCapacity_; i-- > 0;) freeBricks_.push_back(i);
    recordBricks_.assign(static_cast<size_t>(recordCapacity_) * BRICKS_PER_CHUNK, INVALID);
    recordLights_.assign(recordCapacity_, {});
    emissive_.resize(materials.size());
    materialTable_ = materials;
    for (size_t i = 0; i < materials.size(); ++i) emissive_[i] = materials[i].params.x > 0.0f ? 1 : 0;
    sway_.resize(materials.size());
    for (size_t i = 0; i < materials.size(); ++i) sway_[i] = materials[i].params.w > 0.0f ? 1 : 0;

    // Materials and an empty grid are uploaded once, synchronously.
    const size_t matBytes = materials.size() * sizeof(GpuMaterial);
    materials_ = vk.createBuffer(matBytes, usage, false, "world.materials");
    Buffer upload = vk.createBuffer(matBytes + slots * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, "upload");
    std::memcpy(upload.mapped, materials.data(), matBytes);
    std::memset(static_cast<u8*>(upload.mapped) + matBytes, 0, slots * 4);
    vk.immediateSubmit([&](VkCommandBuffer cmd) {
        VkBufferCopy c1{0, 0, matBytes};
        vkCmdCopyBuffer(cmd, upload.buffer, materials_.buffer, 1, &c1);
        VkBufferCopy c2{matBytes, 0, slots * 4};
        vkCmdCopyBuffer(cmd, upload.buffer, grid_.buffer, 1, &c2);
    });
    vk.destroyBuffer(upload);
    log::info("GPU world: {} brick slots ({} MB in {} pools), {} chunk records", brickCapacity_,
              static_cast<size_t>(brickCapacity_) * GPU_BRICK_BYTES / 1048576, brickPools_.size(), recordCapacity_);
}

void GpuWorld::updateMaterials(const std::vector<GpuMaterial>& materials) {
    const size_t bytes = materials.size() * sizeof(GpuMaterial);
    if (bytes != materials_.size) throw std::runtime_error("updateMaterials: material count changed");
    Buffer upload = vk_->createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, "upload");
    std::memcpy(upload.mapped, materials.data(), bytes);
    vk_->immediateSubmit([&](VkCommandBuffer cmd) {
        VkBufferCopy c{0, 0, bytes};
        vkCmdCopyBuffer(cmd, upload.buffer, materials_.buffer, 1, &c);
    });
    vk_->destroyBuffer(upload);
    materialTable_ = materials;
    // Light boxes of chunks already on the GPU keep the old emissive set until they are uploaded again.
    for (size_t i = 0; i < materials.size(); ++i) emissive_[i] = materials[i].params.x > 0.0f ? 1 : 0;
    for (size_t i = 0; i < materials.size(); ++i) sway_[i] = materials[i].params.w > 0.0f ? 1 : 0;
}

void GpuWorld::setGlow(u32 material, float emission) {
    if (material >= materialTable_.size() || !emissive_[material]) return;
    float& x = materialTable_[material].params.x;
    emission = std::max(emission, 1e-5f);
    if (std::abs(emission - x) <= 0.01f * std::max(emission, x)) return; // slow changes in small steps
    x = emission;
    if (std::find(glowChanged_.begin(), glowChanged_.end(), material) == glowChanged_.end()) glowChanged_.push_back(material);
}

void GpuWorld::shutdown() {
    if (!vk_) return;
    vk_->destroyBuffer(grid_);
    vk_->destroyBuffer(occupancy_);
    vk_->destroyBuffer(swayOccupancy_);
    vk_->destroyBuffer(records_);
    for (Buffer& b : brickPools_) vk_->destroyBuffer(b);
    brickPools_.clear();
    vk_->destroyBuffer(materials_);
    for (auto& s : staging_) vk_->destroyBuffer(s);
    freeBricks_.clear();
    freeRecords_.clear();
    recordBricks_.clear();
    recordLights_.clear();
    levelLights_ = {};
    pendingData_.clear();
    pendingOps_.clear();
    for (auto& groups : staged_) groups.clear();
    gridBoxes_ = {};
    outOfMemory_ = false;
}

void GpuWorld::push(int t, VkDeviceSize dstOffset, const void* data, size_t size) {
    const size_t src = pendingData_.size();
    pendingData_.resize(src + size);
    std::memcpy(pendingData_.data() + src, data, size);
    pendingOps_.push_back({t, dstOffset, src, size});
}

u32 GpuWorld::uploadChunk(const Chunk& chunk) {
    const int dense = chunk.denseBrickCount();
    if (freeRecords_.empty() || freeBricks_.size() < static_cast<size_t>(dense)) {
        if (!outOfMemory_) {
            if (freeRecords_.empty())
                log::warn("GPU world memory full: all {} chunk records used, raise renderer.chunkRecords in settings.json",
                          recordCapacity_);
            else
                log::warn("GPU world memory full: {} of {} bricks used, raise renderer.brickBudgetMB in settings.json",
                          brickCapacity_ - freeBricks_.size(), brickCapacity_);
        }
        outOfMemory_ = true;
        return INVALID;
    }
    const u32 record = freeRecords_.back();
    freeRecords_.pop_back();
    std::array<u32, BRICKS_PER_CHUNK> entries{};
    std::vector<LocalLight>& lights = recordLights_[record];
    lights.clear();
    // Emissive voxels: one box per material and brick, merged below.
    auto addLight = [&](MaterialId m, int b, const std::array<int, 3>& lo, const std::array<int, 3>& hi) {
        const int base[3] = {(b % BRICKS_PER_AXIS) * BRICK_SIZE, (b / BRICKS_PER_AXIS % BRICKS_PER_AXIS) * BRICK_SIZE,
                             (b / (BRICKS_PER_AXIS * BRICKS_PER_AXIS)) * BRICK_SIZE};
        LocalLight l{};
        for (int k = 0; k < 3; ++k) {
            l.min[k] = static_cast<u8>(base[k] + lo[k]);
            l.max[k] = static_cast<u8>(base[k] + hi[k]);
        }
        l.material = m;
        lights.push_back(l);
    };
    for (int b = 0; b < BRICKS_PER_CHUNK; ++b) {
        u32& slot = recordBricks_[static_cast<size_t>(record) * BRICKS_PER_CHUNK + b];
        if (const Brick* br = chunk.brick(b)) {
            const u32 bi = freeBricks_.back();
            freeBricks_.pop_back();
            slot = bi;
            entries[b] = bi + 1;
            // Occupancy: bit (cx + 4 cy + 16 cz) is set if the 2^3 cell at (cx, cy, cz) holds a non-air voxel.
            u64 occupancy = 0;
            MaterialId glowMat = AIR; // bounds of the first emissive material in the brick (others: rare, own pass)
            std::array<int, 3> lo{BRICK_SIZE, BRICK_SIZE, BRICK_SIZE}, hi{0, 0, 0};
            bool moreGlow = false, swaying = false, smallIds = true;
            for (int z = 0; z < BRICK_SIZE; ++z)
                for (int y = 0; y < BRICK_SIZE; ++y)
                    for (int x = 0; x < BRICK_SIZE; ++x) {
                        const MaterialId m = br->v[inBrickIndex(x, y, z)];
                        if (m == AIR) continue;
                        occupancy |= u64(1) << ((x >> 1) + 4 * (y >> 1) + 16 * (z >> 1));
                        if (m < sway_.size() && sway_[m]) swaying = true;
                        if (m > SWAY_MATERIAL_MASK) smallIds = false;
                        if (m >= emissive_.size() || !emissive_[m]) continue;
                        if (glowMat == AIR) glowMat = m;
                        if (m != glowMat) {
                            moreGlow = true;
                            continue;
                        }
                        lo = {std::min(lo[0], x), std::min(lo[1], y), std::min(lo[2], z)};
                        hi = {std::max(hi[0], x + 1), std::max(hi[1], y + 1), std::max(hi[2], z + 1)};
                    }
            swaying = swaying && smallIds; // the height shares the voxel word with the material id
            if (swaying) entries[b] |= BRICK_SWAY;
            if (glowMat != AIR) addLight(glowMat, b, lo, hi);
            if (moreGlow) {
                // Further emissive materials in the same brick: one box each.
                std::vector<MaterialId> done{glowMat};
                for (int i = 0; i < BRICK_VOLUME; ++i) {
                    const MaterialId m = br->v[i];
                    if (m == AIR || m >= emissive_.size() || !emissive_[m] ||
                        std::find(done.begin(), done.end(), m) != done.end())
                        continue;
                    done.push_back(m);
                    std::array<int, 3> l2{BRICK_SIZE, BRICK_SIZE, BRICK_SIZE}, h2{0, 0, 0};
                    for (int j = i; j < BRICK_VOLUME; ++j) {
                        if (br->v[j] != m) continue;
                        const int x = j % BRICK_SIZE, y = j / BRICK_SIZE % BRICK_SIZE, z = j / (BRICK_SIZE * BRICK_SIZE);
                        l2 = {std::min(l2[0], x), std::min(l2[1], y), std::min(l2[2], z)};
                        h2 = {std::max(h2[0], x + 1), std::max(h2[1], y + 1), std::max(h2[2], z + 1)};
                    }
                    addLight(m, b, l2, h2);
                }
            }
            const u32 occWords[2] = {static_cast<u32>(occupancy), static_cast<u32>(occupancy >> 32)};
            push(OCCUPANCY, static_cast<VkDeviceSize>(bi) * sizeof(occWords), occWords, sizeof(occWords));
            const u32 mask = (1u << brickPoolShift_) - 1u;
            if (swaying) {
                // Swaying plant voxels carry the number of swaying voxels directly below them (their height above
                // the plant's base, capped at 15) in the top 4 bits, so the ray marcher needs no scan (D-R4).
                Brick enc = *br;
                u64 movers = 0; // cells with voxels that can bend (2+ swaying voxels below)
                const int bx = (b % BRICKS_PER_AXIS) * BRICK_SIZE, by = (b / BRICKS_PER_AXIS % BRICKS_PER_AXIS) * BRICK_SIZE,
                          bz = (b / (BRICKS_PER_AXIS * BRICKS_PER_AXIS)) * BRICK_SIZE;
                for (int z = 0; z < BRICK_SIZE; ++z)
                    for (int x = 0; x < BRICK_SIZE; ++x) {
                        // Count downwards through the chunk column once: below = sway voxels under (x, y).
                        int run = 0;
                        for (int y = by - 1; y >= 0 && run < 15; --y) {
                            const MaterialId m = chunk.get(bx + x, y, bz + z);
                            if (m < sway_.size() && sway_[m]) ++run;
                            else break;
                        }
                        for (int y = 0; y < BRICK_SIZE; ++y) {
                            MaterialId& m = enc.v[inBrickIndex(x, y, z)];
                            if (m < sway_.size() && sway_[m]) {
                                m = static_cast<MaterialId>(m | (std::min(run, 15) << 12));
                                if (run >= 2) movers |= u64(1) << ((x >> 1) + 4 * (y >> 1) + 16 * (z >> 1));
                                ++run;
                            } else {
                                run = 0;
                            }
                        }
                    }
                push(BRICKS + static_cast<int>(bi >> brickPoolShift_), static_cast<VkDeviceSize>(bi & mask) * GPU_BRICK_BYTES,
                     enc.v.data(), GPU_BRICK_BYTES);
                const u32 moverWords[2] = {static_cast<u32>(movers), static_cast<u32>(movers >> 32)};
                push(SWAY_OCCUPANCY, static_cast<VkDeviceSize>(bi) * sizeof(moverWords), moverWords, sizeof(moverWords));
            } else {
                push(BRICKS + static_cast<int>(bi >> brickPoolShift_), static_cast<VkDeviceSize>(bi & mask) * GPU_BRICK_BYTES,
                     br->v.data(), GPU_BRICK_BYTES);
            }
        } else {
            slot = INVALID;
            const MaterialId m = chunk.brickUniform(b);
            entries[b] = m == AIR ? 0u : (World::SLOT_UNIFORM | m);
            if (m != AIR && m < emissive_.size() && emissive_[m]) addLight(m, b, {0, 0, 0}, {BRICK_SIZE, BRICK_SIZE, BRICK_SIZE});
        }
    }
    // Merge touching boxes of the same material (a lamp spanning several bricks becomes one light).
    for (bool merged = true; merged;) {
        merged = false;
        for (size_t i = 0; i < lights.size() && !merged; ++i)
            for (size_t j = i + 1; j < lights.size(); ++j) {
                LocalLight& a = lights[i];
                const LocalLight& c = lights[j];
                if (a.material != c.material) continue;
                bool touch = true;
                for (int k = 0; k < 3; ++k) touch = touch && a.min[k] <= c.max[k] && c.min[k] <= a.max[k];
                if (!touch) continue;
                for (int k = 0; k < 3; ++k) {
                    a.min[k] = std::min(a.min[k], c.min[k]);
                    a.max[k] = std::max(a.max[k], c.max[k]);
                }
                lights.erase(lights.begin() + static_cast<std::ptrdiff_t>(j));
                merged = true;
                break;
            }
    }
    push(RECORDS, static_cast<VkDeviceSize>(record) * sizeof(entries), entries.data(), sizeof(entries));
    return record;
}

void GpuWorld::freeChunk(u32 record) {
    for (int b = 0; b < BRICKS_PER_CHUNK; ++b) {
        u32& slot = recordBricks_[static_cast<size_t>(record) * BRICKS_PER_CHUNK + b];
        if (slot != INVALID) freeBricks_.push_back(slot);
        slot = INVALID;
    }
    recordLights_[record].clear();
    freeRecords_.push_back(record);
    outOfMemory_ = false;
}

void GpuWorld::uploadGrid(int level, const std::vector<u32>& slots, i64vec3 boxMin) {
    push(GRID, static_cast<VkDeviceSize>(level) * slots.size() * 4, slots.data(), slots.size() * 4);
    // Highest box row with content (not generated / missing counts as content): above it a level holds only air,
    // so upward rays can leave the level there (exact, see traceRay).
    const ivec3 g = settings_.grid;
    const int rowOfBoxMin = static_cast<int>(floorMod(boxMin.y, static_cast<i64>(g.y)));
    int topRow = -1;
    for (size_t i = 0; i < slots.size(); ++i) {
        if (slots[i] == 0u) continue;
        const int sy = static_cast<int>((i / static_cast<size_t>(g.x)) % static_cast<size_t>(g.y));
        topRow = std::max(topRow, (sy - rowOfBoxMin + g.y) % g.y);
        if (topRow == g.y - 1) break;
    }
    pendingOps_.back().level = level;
    pendingOps_.back().boxMin = boxMin;
    pendingOps_.back().topChunkY = boxMin.y + topRow + 1;
    {
        // Emissive boxes of all chunks of this level in the box (records and uniform emissive chunks), in level-0 voxels.
        auto list = std::make_shared<std::vector<LightBox>>();
        const i64 scale = i64(1) << level;
        const i64vec3 gs(g);
        for (size_t i = 0; i < slots.size(); ++i) {
            const u32 v = slots[i];
            if (v == 0u || v == World::SLOT_MISSING) continue;
            const bool uniform = (v & World::SLOT_UNIFORM) != 0u;
            const MaterialId um = static_cast<MaterialId>(v & 0xFFFFu);
            if (uniform && (um >= emissive_.size() || !emissive_[um])) continue;
            if (!uniform && recordLights_[v - 1u].empty()) continue;
            const i64vec3 s(static_cast<i64>(i % g.x), static_cast<i64>(i / g.x % g.y), static_cast<i64>(i / (g.x * g.y)));
            const i64vec3 key = boxMin + i64vec3(floorMod(s.x - boxMin.x, gs.x), floorMod(s.y - boxMin.y, gs.y),
                                                 floorMod(s.z - boxMin.z, gs.z));
            const i64vec3 base = key * static_cast<i64>(CHUNK_SIZE);
            if (uniform) {
                list->push_back({base * scale, (base + i64vec3(CHUNK_SIZE)) * scale, um, level});
                continue;
            }
            for (const LocalLight& l : recordLights_[v - 1u])
                list->push_back({(base + i64vec3(l.min[0], l.min[1], l.min[2])) * scale,
                                 (base + i64vec3(l.max[0], l.max[1], l.max[2])) * scale, l.material, level});
        }
        pendingOps_.back().lights = std::move(list);
    }
}

void GpuWorld::uploadPortalGrid(const std::vector<u32>& slots) {
    push(GRID, static_cast<VkDeviceSize>(portalSlots_) * 4, slots.data(), slots.size() * 4);
}

std::vector<GpuWorld::LightBox> GpuWorld::lights() const {
    std::vector<LightBox> out;
    const i64vec3 g(settings_.grid);
    for (int level = 0; level < MAX_LEVELS; ++level) {
        if (!levelLights_[level]) continue;
        if (level == 0) {
            out.insert(out.end(), levelLights_[0]->begin(), levelLights_[0]->end());
            continue;
        }
        // The next finer level's box in level-0 voxels: lights touching it are shown (and listed) there.
        const GridBox& fine = gridBoxes_[level - 1];
        const i64 chunk0 = static_cast<i64>(CHUNK_SIZE) << (level - 1);
        const i64vec3 fmin = fine.min * chunk0, fmax = (fine.min + g) * chunk0;
        for (const LightBox& l : *levelLights_[level]) {
            const bool overlaps = fine.valid && glm::all(glm::lessThan(l.min, fmax)) && glm::all(glm::greaterThan(l.max, fmin));
            if (!overlaps) out.push_back(l);
        }
    }
    return out;
}

void GpuWorld::stageUploads(int frame) {
    std::vector<CopyGroup>& groups = staged_[frame];
    groups.clear();
    uploadedLastFrame_ = 0;
    if (pendingOps_.empty()) return;
    Buffer& staging = staging_[frame];
    groups.emplace_back();
    std::unordered_set<u64> written; // (target, dstOffset) in the current group
    size_t used = 0;
    size_t consumed = 0;
    for (; consumed < pendingOps_.size(); ++consumed) {
        const Op& op = pendingOps_[consumed];
        if (used + op.size > stagingSize_) break;
        // Destination regions of one vkCmdCopyBuffer must not overlap. The same grid level, record or brick can
        // be written twice within one frame (commit + retry, repeated edits, freed and reused slots); writes of
        // one kind always cover the same aligned ranges, so equal offsets are the only possible overlap. On a
        // repeat, start a new group that is ordered after the previous one.
        const u64 key = (static_cast<u64>(op.target) << 56) | op.dstOffset;
        if (!written.insert(key).second) {
            groups.emplace_back();
            written.clear();
            written.insert(key);
        }
        std::memcpy(static_cast<u8*>(staging.mapped) + used, pendingData_.data() + op.srcOffset, op.size);
        groups.back().regions[op.target].push_back({used, op.dstOffset, op.size});
        used += op.size;
        if (op.target == GRID && op.level >= 0) gridBoxes_[op.level] = {op.boxMin, true, op.topChunkY};
        if (op.lights) levelLights_[op.level] = op.lights, ++lightsVersion_;
    }

    uploadedLastFrame_ = used;
    if (consumed == pendingOps_.size()) {
        pendingOps_.clear();
        pendingData_.clear();
    } else {
        // Keep the rest for the next frame (only happens during big streaming bursts).
        const size_t dataStart = pendingOps_[consumed].srcOffset;
        pendingData_.erase(pendingData_.begin(), pendingData_.begin() + static_cast<std::ptrdiff_t>(dataStart));
        pendingOps_.erase(pendingOps_.begin(), pendingOps_.begin() + static_cast<std::ptrdiff_t>(consumed));
        for (Op& op : pendingOps_) op.srcOffset -= dataStart;
    }
}

void GpuWorld::recordUploads(VkCommandBuffer cmd, int frame) {
    const std::vector<CopyGroup>& groups = staged_[frame];
    if (!glowChanged_.empty()) {
        VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1;
        d.pMemoryBarriers = &b;
        b.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        b.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier2(cmd, &d);
        for (const u32 m : glowChanged_)
            vkCmdUpdateBuffer(cmd, materials_.buffer, m * sizeof(GpuMaterial) + offsetof(GpuMaterial, params), sizeof(float),
                              &materialTable_[m].params.x);
        std::swap(b.srcStageMask, b.dstStageMask);
        std::swap(b.srcAccessMask, b.dstAccessMask);
        vkCmdPipelineBarrier2(cmd, &d);
        glowChanged_.clear();
    }
    if (groups.empty()) return;
    std::array<VkBuffer, TARGET_COUNT> targets{};
    targets[GRID] = grid_.buffer;
    targets[RECORDS] = records_.buffer;
    targets[OCCUPANCY] = occupancy_.buffer;
    targets[SWAY_OCCUPANCY] = swayOccupancy_.buffer;
    for (size_t i = 0; i < brickPools_.size(); ++i) targets[BRICKS + i] = brickPools_[i].buffer;
    VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers = &barrier;
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier2(cmd, &dep);
    for (size_t g = 0; g < groups.size(); ++g) {
        if (g > 0) {
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            barrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier2(cmd, &dep);
        }
        for (int t = 0; t < TARGET_COUNT; ++t) {
            const auto& r = groups[g].regions[t];
            if (!r.empty()) vkCmdCopyBuffer(cmd, staging_[frame].buffer, targets[t], static_cast<uint32_t>(r.size()), r.data());
        }
    }
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
    vkCmdPipelineBarrier2(cmd, &dep);
}

GpuWorld::Stats GpuWorld::stats() const {
    return {brickCapacity_ - static_cast<u32>(freeBricks_.size()), brickCapacity_,
            recordCapacity_ - static_cast<u32>(freeRecords_.size()), recordCapacity_, pendingData_.size(), outOfMemory_,
            uploadedLastFrame_};
}

} // namespace vox
