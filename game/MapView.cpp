#include "MapView.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "core/Profiler.hpp"

#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>
#include <thread>

namespace game {

namespace {

void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage,
             VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = srcStage;
    b.srcAccessMask = srcAccess;
    b.dstStageMask = dstStage;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &di);
}

i64 floorDivI(i64 a, i64 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

ImU32 toImColor(vec3 srgb, float alpha = 1.0f) {
    return IM_COL32(static_cast<int>(std::clamp(srgb.r, 0.0f, 1.0f) * 255), static_cast<int>(std::clamp(srgb.g, 0.0f, 1.0f) * 255),
                    static_cast<int>(std::clamp(srgb.b, 0.0f, 1.0f) * 255), static_cast<int>(alpha * 255));
}

// "Nice" length (1, 2, 5 x 10^n) close to `target`.
double niceLength(double target) {
    const double e = std::pow(10.0, std::floor(std::log10(target)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * e >= target * 0.7) return m * e;
    return 10.0 * e;
}

std::string formatMeters(double m) {
    if (m >= 1000.0) return std::format("{:g} km", m / 1000.0);
    return std::format("{:g} m", m);
}

const char* caveStateLabel(CaveSample::State s) {
    switch (s) {
    case CaveSample::ROCK: return "Fels";
    case CaveSample::AIR: return "Hoehle";
    case CaveSample::LIQUID: return "Fluessigkeit";
    case CaveSample::OPEN_AIR: return "ueber der Oberflaeche";
    case CaveSample::OPEN_WATER: return "Wasser (Oberflaeche)";
    }
    return "?";
}

} // namespace

size_t MapView::KeyHash::operator()(const Key& k) const {
    return static_cast<size_t>(hash3(k.tx, k.zoom, k.tz, k.params));
}

MapView::MapView(VulkanContext& vk, Renderer& renderer, JobSystem& jobs, const WorldGenerator& gen)
    : vk_(vk), gen_(&gen), jobs_(jobs), shared_(std::make_shared<Shared>()), renderer_(renderer), ground_(jobs), search_(jobs),
      targets_(searchTargets(gen)) {
    shared_->gen = &gen;
    // The overlay renders into an sRGB swapchain: use an sRGB texture so colors are not encoded twice.
    const VkFormat swap = renderer.swapchainFormat();
    const bool srgb = swap == VK_FORMAT_B8G8R8A8_SRGB || swap == VK_FORMAT_R8G8B8A8_SRGB;
    atlas_ = vk.createImage2D({ATLAS, ATLAS}, srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, "map atlas");
    vk.immediateSubmit([&](VkCommandBuffer cmd) {
        barrier(cmd, atlas_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkClearColorValue clear{{0.0f, 0.0f, 0.0f, 1.0f}};
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, atlas_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &range);
        barrier(cmd, atlas_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST; // nearest: no bleeding between atlas slots
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 0.0f;
    VK_CHECK(vkCreateSampler(vk.device, &sci, nullptr, &sampler_));
    texture_ = ImGui_ImplVulkan_AddTexture(sampler_, atlas_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    for (auto& b : staging_)
        b = vk.createBuffer(static_cast<VkDeviceSize>(MAX_UPLOADS) * TILE * TILE * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true,
                            "map staging");
    freeSlots_.reserve(SLOTS);
    for (int i = SLOTS - 1; i >= 0; --i) freeSlots_.push_back(i);
    slotOwner_.resize(SLOTS);
    hookId_ = renderer.addUploadHook([this](VkCommandBuffer cmd, int slot) { recordUploads(cmd, slot); });
}

void MapView::stopJobs() {
    ground_.stop();
    shared_->alive = false; // queued jobs return immediately, running ones finish their tile
    while (shared_->inFlight.load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void MapView::setGenerator(const WorldGenerator& gen) {
    stopJobs();
    search_.cancel();
    targets_ = searchTargets(gen);
    searchSel_ = std::min(searchSel_, std::max(0, static_cast<int>(targets_.size()) - 1));
    found_.reset();
    searchMsg_.clear();
    gen_ = &gen;
    shared_ = std::make_shared<Shared>();
    shared_->gen = &gen;
    tiles_.clear();
    uploads_.clear();
    requests_.clear();
    freeSlots_.clear();
    for (int i = SLOTS - 1; i >= 0; --i) freeSlots_.push_back(i);
    viewPois_.clear();
    poiCenter_ = dvec2(1e30);
    poiQuery_ = {}, hoverQuery_ = {}, hover_ = {};
}

MapView::~MapView() {
    stopJobs();
    renderer_.removeUploadHook(hookId_);
    vkDeviceWaitIdle(vk_.device);
    ImGui_ImplVulkan_RemoveTexture(texture_);
    vkDestroySampler(vk_.device, sampler_, nullptr);
    vk_.destroyImage(atlas_);
    for (auto& b : staging_) vk_.destroyBuffer(b);
}

void MapView::setFullscreen(bool open, const dvec3& player) {
    fullscreen_ = open;
    if (open) {
        follow_ = true;
        center_ = dvec2(player.x, player.z);
    }
}

// ------------------------------------------------------------------------------------------
// Tile cache
// ------------------------------------------------------------------------------------------

void MapView::recordUploads(VkCommandBuffer cmd, int frameSlot) {
    if (uploads_.empty()) return;
    const int n = std::min<int>(MAX_UPLOADS, static_cast<int>(uploads_.size()));
    Buffer& staging = staging_[frameSlot];
    std::vector<VkBufferImageCopy> regions(n);
    for (int i = 0; i < n; ++i) {
        const auto& [slot, pixels] = uploads_[i];
        const VkDeviceSize offset = static_cast<VkDeviceSize>(i) * TILE * TILE * 4;
        std::memcpy(static_cast<u8*>(staging.mapped) + offset, pixels.data(), TILE * TILE * 4);
        VkBufferImageCopy& r = regions[i];
        r.bufferOffset = offset;
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageOffset = {(slot % SLOTS_PER_ROW) * TILE, (slot / SLOTS_PER_ROW) * TILE, 0};
        r.imageExtent = {TILE, TILE, 1};
    }
    vmaFlushAllocation(vk_.allocator, staging.allocation, 0, VK_WHOLE_SIZE);
    // The barrier also orders against the overlay of earlier frames still sampling a reused slot.
    barrier(cmd, atlas_.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(cmd, staging.buffer, atlas_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<u32>(n),
                           regions.data());
    barrier(cmd, atlas_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    for (int i = 0; i < n; ++i) {
        const int slot = uploads_[i].first;
        if (auto it = tiles_.find(slotOwner_[slot]); it != tiles_.end() && it->second.slot == slot) it->second.ready = true;
    }
    uploads_.erase(uploads_.begin(), uploads_.begin() + n);
}

int MapView::allocateSlot() {
    if (!freeSlots_.empty()) {
        const int s = freeSlots_.back();
        freeSlots_.pop_back();
        return s;
    }
    // Evict the least recently used uploaded tile that was not drawn this frame.
    auto victim = tiles_.end();
    for (auto it = tiles_.begin(); it != tiles_.end(); ++it)
        if (it->second.ready && it->second.lastUsed < frame_ && (victim == tiles_.end() || it->second.lastUsed < victim->second.lastUsed))
            victim = it;
    if (victim == tiles_.end()) return -1;
    const int s = victim->second.slot;
    tiles_.erase(victim);
    return s;
}

void MapView::collectResults() {
    std::vector<Result> done;
    {
        std::lock_guard lock(shared_->mutex);
        done.swap(shared_->done);
    }
    for (Result& r : done) {
        auto it = tiles_.find(r.key);
        if (it == tiles_.end() || it->second.slot >= 0) continue;
        const int slot = allocateSlot();
        it = tiles_.find(r.key); // eviction may have rehashed
        if (it == tiles_.end()) {
            if (slot >= 0) freeSlots_.push_back(slot);
            continue;
        }
        if (slot < 0) {
            it->second.requested = false; // atlas full of visible tiles: ask again later
            continue;
        }
        it->second.slot = slot;
        slotOwner_[slot] = r.key;
        uploads_.emplace_back(slot, std::move(r.pixels));
    }
}

void MapView::submitRequests() {
    std::sort(requests_.begin(), requests_.end(), [](const Request& a, const Request& b) { return a.priority < b.priority; });
    // Leave threads for world streaming.
    const int maxInFlight = std::max(1, static_cast<int>(jobs_.threadCount()) / 2);
    for (const Request& r : requests_) {
        if (shared_->inFlight.load() >= maxInFlight) break;
        Tile& t = tiles_[r.key];
        if (t.requested) continue;
        t.requested = true;
        shared_->inFlight++;
        jobs_.submit(-1.0f, [sh = shared_, key = r.key, params = r.params] {
            if (sh->alive) {
                Result res{key, std::vector<u32>(TILE * TILE)};
                const i64 step = i64(1) << key.zoom;
                renderMapTile(*sh->gen, params, key.tx * TILE * step, key.tz * TILE * step, TILE, static_cast<int>(step),
                              res.pixels.data());
                std::lock_guard lock(sh->mutex);
                sh->done.push_back(std::move(res));
            }
            sh->inFlight--;
        }, "Kartenkachel");
    }
    requests_.clear();

    // Forget tiles that never got data and are no longer wanted.
    if (frame_ % 120 == 0)
        std::erase_if(tiles_, [&](const auto& kv) {
            return kv.second.slot < 0 && !kv.second.requested && kv.second.lastUsed + 60 < frame_;
        });
}

void MapView::drawTiles(ImDrawList* dl, ImVec2 p0, ImVec2 p1, dvec2 center, double vpp) {
    // A tile pixel covers 0.76..1.5 screen pixels; coarser if the view would need too much of the atlas.
    int zoom = std::clamp(static_cast<int>(std::floor(std::log2(vpp) + 0.4)), 0, MAX_ZOOM);
    const ImVec2 mid((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    const double wx0 = center.x + (p0.x - mid.x) * vpp, wx1 = center.x + (p1.x - mid.x) * vpp;
    const double wz0 = center.y + (p0.y - mid.y) * vpp, wz1 = center.y + (p1.y - mid.y) * vpp;
    i64 tileVox = 0, tx0 = 0, tx1 = 0, tz0 = 0, tz1 = 0;
    for (;; ++zoom) {
        tileVox = TILE * (i64(1) << zoom);
        tx0 = floorDivI(static_cast<i64>(std::floor(wx0)), tileVox), tx1 = floorDivI(static_cast<i64>(std::floor(wx1)), tileVox);
        tz0 = floorDivI(static_cast<i64>(std::floor(wz0)), tileVox), tz1 = floorDivI(static_cast<i64>(std::floor(wz1)), tileVox);
        if ((tx1 - tx0 + 1) * (tz1 - tz0 + 1) <= SLOTS / 3 || zoom >= MAX_ZOOM) break;
    }
    const u64 pk = params_.key();
    const float uvTile = static_cast<float>(TILE) / ATLAS;
    auto slotUv = [&](int slot) { return ImVec2((slot % SLOTS_PER_ROW) * uvTile, (slot / SLOTS_PER_ROW) * uvTile); };
    auto toScreen = [&](double wx, double wz) {
        return ImVec2(static_cast<float>(mid.x + (wx - center.x) / vpp), static_cast<float>(mid.y + (wz - center.y) / vpp));
    };

    dl->PushClipRect(p0, p1, true);
    dl->AddRectFilled(p0, p1, IM_COL32(18, 20, 24, 255));
    const ImTextureID tex = reinterpret_cast<ImTextureID>(texture_);
    for (i64 tz = tz0; tz <= tz1; ++tz)
        for (i64 tx = tx0; tx <= tx1; ++tx) {
            const ImVec2 a = toScreen(static_cast<double>(tx * tileVox), static_cast<double>(tz * tileVox));
            const ImVec2 b = toScreen(static_cast<double>((tx + 1) * tileVox), static_cast<double>((tz + 1) * tileVox));
            const Key key{pk, zoom, tx, tz};
            Tile& t = tiles_[key];
            t.lastUsed = frame_;
            if (t.ready) {
                const ImVec2 uv = slotUv(t.slot);
                dl->AddImage(tex, a, b, uv, ImVec2(uv.x + uvTile, uv.y + uvTile));
                continue;
            }
            missingVisible_++;
            const float dist = std::hypot((a.x + b.x) * 0.5f - mid.x, (a.y + b.y) * 0.5f - mid.y);
            if (!t.requested) requests_.push_back({key, params_, dist});
            // Placeholder: part of a cached coarser tile. Request a coarse overview first (covers 16 tiles).
            bool placeholder = false;
            for (int k = 1; k <= 4 && zoom + k <= MAX_ZOOM; ++k) {
                const i64 f = i64(1) << k;
                const Key pkey{pk, zoom + k, floorDivI(tx, f), floorDivI(tz, f)};
                auto it = tiles_.find(pkey);
                if (k == 2 && (it == tiles_.end() || !it->second.requested)) {
                    requests_.push_back({pkey, params_, dist - 1e6f});
                    it = tiles_.find(pkey);
                }
                if (it == tiles_.end() || !it->second.ready) continue;
                it->second.lastUsed = frame_;
                const ImVec2 uv = slotUv(it->second.slot);
                const float sub = uvTile / static_cast<float>(f);
                const ImVec2 uv0(uv.x + static_cast<float>(tx - pkey.tx * f) * sub, uv.y + static_cast<float>(tz - pkey.tz * f) * sub);
                dl->AddImage(tex, a, b, uv0, ImVec2(uv0.x + sub, uv0.y + sub));
                placeholder = true;
                break;
            }
            if (!placeholder) dl->AddRect(a, b, IM_COL32(60, 64, 72, 255));
        }
    dl->PopClipRect();
}

// ------------------------------------------------------------------------------------------
// Overlays and UI
// ------------------------------------------------------------------------------------------

void MapView::refreshPois(dvec2 center, double radiusVox) {
    if (poiQuery_) return; // see draw()
    const double maxRadius = 6000.0 / gen_->voxelSize();
    radiusVox = std::min(radiusVox, maxRadius);
    if (glm::length(center - poiCenter_) < radiusVox * 0.25 && radiusVox < poiRadius_ * 1.5 && radiusVox > poiRadius_ / 1.5)
        return;
    poiQuery_ = ground_.ask<std::vector<PointOfInterest>>(*gen_, -1.0f, [center, r = radiusVox * 1.2](const WorldGenerator& g, const std::atomic<bool>& alive) {
        return placesAround(g, dvec3(center.x, 0.0, center.y), r, alive);
    }, "Orte");
    poiCenter_ = center;
    poiRadius_ = radiusVox;
}

void MapView::drawOverlays(ImDrawList* dl, ImVec2 p0, ImVec2 p1, dvec2 center, double vpp, const Frame& frame, bool labels) {
    const ImVec2 mid((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    auto toScreen = [&](double wx, double wz) {
        return ImVec2(static_cast<float>(mid.x + (wx - center.x) / vpp), static_cast<float>(mid.y + (wz - center.y) / vpp));
    };
    dl->PushClipRect(p0, p1, true);

    if (showGrid_) {
        // Chunk grid when it is at least 8 px wide, else the coarsest of 256 / 2048 / 16384 voxels that fits.
        double spacing = CHUNK_SIZE;
        for (double s : {256.0, 2048.0, 16384.0, 131072.0})
            if (spacing / vpp < 8.0) spacing = s;
        const double wx0 = center.x + (p0.x - mid.x) * vpp, wx1 = center.x + (p1.x - mid.x) * vpp;
        const double wz0 = center.y + (p0.y - mid.y) * vpp, wz1 = center.y + (p1.y - mid.y) * vpp;
        const ImU32 col = IM_COL32(255, 255, 255, 50);
        for (double x = std::floor(wx0 / spacing) * spacing; x <= wx1; x += spacing)
            dl->AddLine(toScreen(x, wz0), toScreen(x, wz1), col);
        for (double z = std::floor(wz0 / spacing) * spacing; z <= wz1; z += spacing)
            dl->AddLine(toScreen(wx0, z), toScreen(wx1, z), col);
    }

    if (showPois_ || showCaves_) {
        const auto& pois = labels ? viewPois_ : *frame.pois;
        const bool caveLayer = mapLayerUsesDepth(params_.layer);
        for (const auto& p : pois) {
            const bool cave = p.kind == "cave";
            if (!(cave ? showCaves_ : showPois_)) continue;
            const ImVec2 s = toScreen(p.position.x, p.position.z);
            if (s.x < p0.x - 50 || s.y < p0.y - 20 || s.x > p1.x + 50 || s.y > p1.y + 20) continue;
            const bool village = p.kind == "village";
            const float r = village ? 5.0f : cave ? (caveLayer ? 6.5f : 5.5f) : 3.5f;
            if (cave) {
                // Grey rock disc with a dark arched mouth.
                dl->AddCircleFilled(s, r, IM_COL32(165, 155, 140, 255));
                dl->AddCircle(s, r, IM_COL32(0, 0, 0, 255), 0, 1.5f);
                const ImVec2 c(s.x, s.y + r * 0.5f);
                const float m = r * 0.6f;
                dl->PathArcTo(c, m, glm::pi<float>(), 2.0f * glm::pi<float>());
                dl->PathLineTo(ImVec2(c.x + m, c.y + r * 0.15f));
                dl->PathLineTo(ImVec2(c.x - m, c.y + r * 0.15f));
                dl->PathFillConvex(IM_COL32(25, 18, 12, 255));
            } else if (village) {
                dl->AddRectFilled(ImVec2(s.x - r, s.y - r), ImVec2(s.x + r, s.y + r), IM_COL32(230, 50, 40, 255));
                dl->AddRect(ImVec2(s.x - r, s.y - r), ImVec2(s.x + r, s.y + r), IM_COL32(0, 0, 0, 255));
            } else {
                dl->AddQuadFilled(ImVec2(s.x, s.y - r), ImVec2(s.x + r, s.y), ImVec2(s.x, s.y + r), ImVec2(s.x - r, s.y),
                                  IM_COL32(255, 220, 40, 255));
                dl->AddQuad(ImVec2(s.x, s.y - r), ImVec2(s.x + r, s.y), ImVec2(s.x, s.y + r), ImVec2(s.x - r, s.y),
                            IM_COL32(0, 0, 0, 255));
            }
            // Cave layers: only caves (named from 2 m/px) and villages; elsewhere caves from 1 m/px (they are many).
            const double mpp = vpp * gen_->voxelSize();
            const bool named = village || (cave ? mpp < (caveLayer ? 2.0 : 1.0) : vpp < 40.0 && !caveLayer);
            if (labels && named) {
                const ImVec2 tp(s.x + r + 3, s.y - 7);
                dl->AddText(ImVec2(tp.x + 1, tp.y + 1), IM_COL32(0, 0, 0, 200), p.name.c_str());
                dl->AddText(tp, cave ? IM_COL32(225, 215, 200, 255) : IM_COL32(255, 255, 255, 230), p.name.c_str());
            }
        }
    }

    // Bookmarks: cyan pins.
    if (showPois_ && frame.bookmarks) {
        const float vs = gen_->voxelSize();
        for (const Bookmark& b : *frame.bookmarks) {
            const ImVec2 s = toScreen(b.camera.pos.x / vs, b.camera.pos.z / vs);
            if (s.x < p0.x - 50 || s.y < p0.y - 20 || s.x > p1.x + 50 || s.y > p1.y + 20) continue;
            dl->AddCircleFilled(s, 4.5f, IM_COL32(60, 220, 255, 255));
            dl->AddCircle(s, 4.5f, IM_COL32(0, 0, 0, 255), 0, 1.5f);
            if (labels) {
                const ImVec2 tp(s.x + 7, s.y - 7);
                dl->AddText(ImVec2(tp.x + 1, tp.y + 1), IM_COL32(0, 0, 0, 200), b.name.c_str());
                dl->AddText(tp, IM_COL32(150, 235, 255, 255), b.name.c_str());
            }
        }
    }

    // Search result: magenta ring with cross.
    if (found_) {
        const ImVec2 s = toScreen(found_->position.x, found_->position.z);
        const ImU32 col = IM_COL32(255, 60, 220, 255);
        dl->AddCircle(s, 9.0f, IM_COL32(0, 0, 0, 255), 0, 4.0f);
        dl->AddCircle(s, 9.0f, col, 0, 2.0f);
        dl->AddLine(ImVec2(s.x - 13, s.y), ImVec2(s.x - 5, s.y), col, 2.0f);
        dl->AddLine(ImVec2(s.x + 5, s.y), ImVec2(s.x + 13, s.y), col, 2.0f);
        dl->AddLine(ImVec2(s.x, s.y - 13), ImVec2(s.x, s.y - 5), col, 2.0f);
        dl->AddLine(ImVec2(s.x, s.y + 5), ImVec2(s.x, s.y + 13), col, 2.0f);
        if (labels) {
            const ImVec2 tp(s.x + 14, s.y - 7);
            dl->AddText(ImVec2(tp.x + 1, tp.y + 1), IM_COL32(0, 0, 0, 200), found_->name.c_str());
            dl->AddText(tp, IM_COL32(255, 170, 240, 255), found_->name.c_str());
        }
    }

    // Player arrow (screen down = +z).
    const ImVec2 s = toScreen(frame.player.x, frame.player.z);
    vec2 dir(frame.forward.x, frame.forward.z);
    dir = glm::length(dir) > 1e-4f ? glm::normalize(dir) : vec2(0, -1);
    const vec2 perp(-dir.y, dir.x);
    auto pt = [&](vec2 v) { return ImVec2(s.x + v.x, s.y + v.y); };
    const ImVec2 tip = pt(dir * 11.0f), left = pt(-dir * 6.0f + perp * 7.0f), back = pt(-dir * 3.0f), right = pt(-dir * 6.0f - perp * 7.0f);
    dl->AddQuadFilled(tip, left, back, right, IM_COL32(255, 255, 255, 255));
    dl->AddQuad(tip, left, back, right, IM_COL32(0, 0, 0, 255), 1.5f);
    dl->PopClipRect();
}

void MapView::drawMinimap(const Frame& frame) {
    const ImGuiIO& io = ImGui::GetIO();
    const float size = miniSize_;
    const ImVec2 p0(io.DisplaySize.x - size - 10.0f, 10.0f), p1(io.DisplaySize.x - 10.0f, 10.0f + size);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const dvec2 center(frame.player.x, frame.player.z);
    drawTiles(dl, p0, p1, center, miniVpp_);
    drawOverlays(dl, p0, p1, center, miniVpp_, frame, false);
    dl->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), IM_COL32(0, 0, 0, 220), 0.0f, 0, 2.0f);
    dl->AddText(ImVec2((p0.x + p1.x) * 0.5f - 3, p0.y + 3), IM_COL32(255, 255, 255, 230), "N");
    std::string caption = mapLayerLabel(params_.layer);
    if (mapLayerUsesDepth(params_.layer))
        caption += params_.absolute ? std::format(" (y {:.0f} m)", params_.y) : std::format(" ({:.0f} m tief)", params_.depth);
    caption += "  " + formatMeters(niceLength(size * 0.25 * miniVpp_ * gen_->voxelSize())) + "/Strich";
    const double tick = niceLength(size * 0.25 * miniVpp_ * gen_->voxelSize()) / gen_->voxelSize() / miniVpp_;
    dl->AddLine(ImVec2(p0.x + 6, p1.y - 6), ImVec2(p0.x + 6 + static_cast<float>(tick), p1.y - 6), IM_COL32(255, 255, 255, 230), 2.0f);
    const ImVec2 ts = ImGui::CalcTextSize(caption.c_str());
    dl->AddRectFilled(ImVec2(p1.x - ts.x - 6, p1.y + 2), ImVec2(p1.x, p1.y + ts.y + 6), IM_COL32(0, 0, 0, 140));
    dl->AddText(ImVec2(p1.x - ts.x - 3, p1.y + 4), IM_COL32(255, 255, 255, 230), caption.c_str());
}

std::optional<MapView::Action> MapView::drawPanel(const Frame& frame) {
    std::optional<Action> action;
    const float vs = gen_->voxelSize();
    ImGui::TextUnformatted("Karte  (M / Esc schliesst)");
    ImGui::Separator();
    drawSearch(frame, action);
    ImGui::Separator();
    int layer = static_cast<int>(params_.layer);
    for (int i = 0; i < static_cast<int>(MapLayer::Count); ++i) {
        const std::string label = std::format("{}: {}", i + 1, mapLayerLabel(static_cast<MapLayer>(i)));
        if (ImGui::RadioButton(label.c_str(), layer == i)) layer = i;
    }
    params_.layer = static_cast<MapLayer>(layer);
    if (mapLayerUsesDepth(params_.layer)) {
        ImGui::Checkbox("Absolute Hoehe", &params_.absolute);
        if (params_.absolute) {
            ImGui::SliderFloat("Hoehe", &params_.y, -300.0f, 300.0f, "%.0f m");
            if (ImGui::Button("Spielerhoehe")) params_.y = static_cast<float>(std::round(frame.player.y * vs));
        } else {
            ImGui::SliderFloat("Tiefe", &params_.depth, 1.0f, 200.0f, "%.0f m", ImGuiSliderFlags_Logarithmic);
        }
    }
    ImGui::Checkbox("Hoehenlinien", &params_.contours);
    ImGui::SameLine();
    ImGui::Checkbox("Gitter", &showGrid_);
    ImGui::Checkbox("Orte", &showPois_);
    ImGui::SameLine();
    ImGui::Checkbox("Hoehleneingaenge", &showCaves_);
    ImGui::Checkbox("Spieler folgen", &follow_);
    ImGui::Checkbox("Minimap", &minimap_);
    float miniMpp = static_cast<float>(miniVpp_ * vs);
    if (ImGui::SliderFloat("Minimap", &miniMpp, 0.1f, 50.0f, "%.1f m/px", ImGuiSliderFlags_Logarithmic))
        miniVpp_ = miniMpp / vs;
    ImGui::SliderFloat("Groesse", &miniSize_, 120.0f, 400.0f, "%.0f px");

    ImGui::Separator();
    ImGui::Text("Massstab: %.2f m/px", vpp_ * vs);
    int cached = 0;
    for (const auto& [k, t] : tiles_) cached += t.ready ? 1 : 0;
    ImGui::Text("Kacheln: %d/%d im Atlas, %d in Arbeit", cached, SLOTS, shared_->inFlight.load());
    ImGui::Text("Fehlend (sichtbar): %d", missingVisible_);

    ImGui::Separator();
    ImGui::TextUnformatted("Legende");
    for (const MapLegendEntry& e : mapLegend(*gen_, params_)) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + h, p.y + h), toImColor(e.color));
        ImGui::Dummy(ImVec2(h, h));
        ImGui::SameLine();
        ImGui::TextUnformatted(e.label.c_str());
    }
    if (frame.bookmarks && !frame.bookmarks->empty()) {
        ImGui::Separator();
        ImGui::TextUnformatted("Bookmarks (bm add <name>)");
        for (const Bookmark& b : *frame.bookmarks) {
            if (ImGui::SmallButton(b.name.c_str())) action = Action{{}, b};
            if (!b.note.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", b.note.c_str());
        }
    }
    ImGui::Separator();
    ImGui::TextWrapped("Ziehen: verschieben | Mausrad: zoomen | Klick: teleportieren "
                       "(Hoehlen-Ebene: in die Hoehle, sonst auf die Oberflaeche) | 1-6: Ebene");
    return action;
}

void MapView::drawSearch(const Frame& frame, std::optional<Action>& action) {
    ImGui::TextUnformatted("Naechstes Vorkommen suchen");
    if (targets_.empty()) return;
    searchSel_ = std::clamp(searchSel_, 0, static_cast<int>(targets_.size()) - 1);
    const auto display = [](const SearchTarget& t) { return t.parent.empty() ? t.label : t.label + " (" + t.parent + ")"; };
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##searchtarget", display(targets_[searchSel_]).c_str(), ImGuiComboFlags_HeightLarge)) {
        static constexpr const char* GROUPS[] = {"Biome", "Mikrobiome", "Orte", "Wunder", "Strukturen"};
        int group = -1;
        for (int i = 0; i < static_cast<int>(targets_.size()); ++i) {
            const int g = static_cast<int>(targets_[i].kind);
            if (g != group) ImGui::SeparatorText(GROUPS[group = g]);
            ImGui::PushID(i);
            if (ImGui::Selectable(display(targets_[i]).c_str(), i == searchSel_)) searchSel_ = i;
            if (i == searchSel_) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SliderFloat("Umkreis", &searchRadiusKm_, 1.0f, 20.0f, "%.0f km");
    if (search_.running()) {
        const float f = static_cast<float>(search_.searchedRadiusM() / std::max(1.0, search_.maxRadiusM()));
        ImGui::ProgressBar(f, ImVec2(-1, 0), std::format("{:.1f} / {:.0f} km", search_.searchedRadiusM() / 1000.0,
                                                         search_.maxRadiusM() / 1000.0).c_str());
        if (ImGui::Button("Abbrechen")) {
            search_.cancel();
            searchMsg_ = "Abgebrochen";
        }
        return;
    }
    const auto start = [&](bool teleport) { startSearch(targets_[searchSel_].name, frame.player, searchRadiusKm_, teleport); };
    if (ImGui::Button("Zeigen")) start(false);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Naechstes Vorkommen suchen und auf der Karte markieren");
    ImGui::SameLine();
    if (ImGui::Button("Hinbringen")) start(true);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Naechstes Vorkommen suchen und dorthin teleportieren");
    if (found_) {
        ImGui::SameLine();
        if (ImGui::Button("Teleport")) action = Action{toPoint(found_->position, 2.0), {}};
    }
    if (!searchMsg_.empty()) ImGui::TextWrapped("%s", searchMsg_.c_str());
}

nlohmann::json MapView::settings() const {
    const double vs = gen_->voxelSize();
    nlohmann::json j = {
        {"layer", mapLayerId(params_.layer)},
        {"absolute", params_.absolute},
        {"depth", params_.depth},
        {"y", params_.y},
        {"contours", params_.contours},
        {"places", showPois_},
        {"caves", showCaves_},
        {"grid", showGrid_},
        {"minimap", minimap_},
        {"minimapScale", miniVpp_ * vs}, // m per pixel
        {"minimapSize", miniSize_},
        {"searchRadiusKm", searchRadiusKm_},
    };
    if (vpp_ > 0) j["scale"] = vpp_ * vs; // full-screen map, m per pixel
    if (!targets_.empty()) j["searchTarget"] = targets_[std::clamp<size_t>(searchSel_, 0, targets_.size() - 1)].name;
    return j;
}

void MapView::applySettings(const nlohmann::json& j) {
    const double vs = gen_->voxelSize();
    if (const auto layer = parseMapLayer(j.value("layer", std::string()))) params_.layer = *layer;
    params_.absolute = j.value("absolute", params_.absolute);
    params_.depth = j.value("depth", params_.depth);
    params_.y = j.value("y", params_.y);
    params_.contours = j.value("contours", params_.contours);
    showPois_ = j.value("places", showPois_);
    showCaves_ = j.value("caves", showCaves_);
    showGrid_ = j.value("grid", showGrid_);
    minimap_ = j.value("minimap", minimap_);
    miniVpp_ = std::clamp(j.value("minimapScale", miniVpp_ * vs), 0.1, 50.0) / vs;
    miniSize_ = std::clamp(j.value("minimapSize", miniSize_), 120.0f, 400.0f);
    searchRadiusKm_ = std::clamp(j.value("searchRadiusKm", searchRadiusKm_), 1.0f, 20.0f);
    if (j.contains("scale")) vpp_ = std::clamp(j.value("scale", 1.0) / vs, 0.25, std::ldexp(1.0, MAX_ZOOM) * 1.5);
    for (size_t i = 0; i < targets_.size(); ++i)
        if (targets_[i].name == j.value("searchTarget", std::string())) searchSel_ = static_cast<int>(i);
}

bool MapView::startSearch(const std::string& query, dvec3 from, float radiusKm, bool teleport) {
    const SearchTarget* t = findSearchTarget(targets_, query);
    if (!t) return false;
    searchSel_ = static_cast<int>(t - targets_.data());
    searchRadiusKm_ = radiusKm;
    search_.start(*gen_, *t, from, radiusKm * 1000.0);
    searchTeleport_ = teleport;
    found_.reset();
    searchMsg_.clear();
    return true;
}

std::optional<MapView::Action> MapView::updateSearch() {
    if (!search_.update()) return std::nullopt;
    const WorldSearch::Result& r = search_.result();
    const float vs = gen_->voxelSize();
    if (!r.found) {
        found_.reset();
        searchMsg_ = std::format("{}: nichts im Umkreis von {:.0f} km", search_.target().label, search_.maxRadiusM() / 1000.0);
        log::info("{}", searchMsg_);
        return std::nullopt;
    }
    found_ = r;
    const std::string dist = r.distanceM >= 1000.0 ? std::format("{:.1f} km", r.distanceM / 1000.0)
                                                   : std::format("{:.0f} m", r.distanceM);
    searchMsg_ = std::format("{}: {} entfernt (x {:.0f}, z {:.0f})", r.name, dist, r.position.x * vs, r.position.z * vs);
    log::info("{}", searchMsg_);
    center_ = dvec2(r.position.x, r.position.z);
    follow_ = false;
    if (!searchTeleport_) return std::nullopt;
    return Action{toPoint(r.position, 2.0), {}};
}

std::optional<MapView::Action> MapView::drawFullscreen(const Frame& frame) {
    const ImGuiIO& io = ImGui::GetIO();
    const float vs = gen_->voxelSize();
    if (follow_) center_ = dvec2(frame.player.x, frame.player.z);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("##worldmap", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    const float panelW = 290.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 size(std::max(64.0f, avail.x - panelW - ImGui::GetStyle().ItemSpacing.x), std::max(64.0f, avail.y));
    if (vpp_ <= 0) vpp_ = 2.0 * viewRadiusM_ / vs / std::min(size.x, size.y);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);
    const ImVec2 mid((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    ImGui::InvisibleButton("##maparea", size);
    const bool hovered = ImGui::IsItemHovered();
    auto toWorld = [&](ImVec2 s) { return center_ + dvec2(s.x - mid.x, s.y - mid.y) * vpp_; };

    // Marker under the mouse (places and cave entrances drawn last frame).
    const PointOfInterest* marker = nullptr;
    if (hovered) {
        float best = 10.0f * 10.0f;
        for (const PointOfInterest& p : viewPois_) {
            if (!(p.kind == "cave" ? showCaves_ : showPois_)) continue;
            const float dx = static_cast<float>(mid.x + (p.position.x - center_.x) / vpp_) - io.MousePos.x;
            const float dy = static_cast<float>(mid.y + (p.position.z - center_.y) / vpp_) - io.MousePos.y;
            if (dx * dx + dy * dy < best) {
                best = dx * dx + dy * dy;
                marker = &p;
            }
        }
    }

    std::optional<Action> action;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
        center_ -= dvec2(io.MouseDelta.x, io.MouseDelta.y) * vpp_;
        follow_ = false;
    }
    if (ImGui::IsItemDeactivated() && hovered && io.MouseDragMaxDistanceSqr[0] < 9.0f && marker) {
        // Next to the place on the ground, like `tp <ort>`.
        const dvec2 xz(marker->position.x, marker->position.z + 6.0 / vs);
        action = Action{toGround(xz), {}};
    } else if (ImGui::IsItemDeactivated() && hovered && io.MouseDragMaxDistanceSqr[0] < 9.0f) {
        const dvec2 w = toWorld(io.MousePos);
        action = Action{{[w, params = params_](const WorldGenerator& g, const std::atomic<bool>&) {
            const MapProbe probe = probeMap(g, params, w.x, w.y);
            if (mapLayerUsesDepth(params.layer) && probe.cave.state == CaveSample::AIR) return Landing{dvec3(w.x, probe.sectionY, w.y), 0.0};
            return Landing{dvec3(w.x, std::max(probe.surface.height, g.seaLevelVoxels()), w.y), 2.0};
        }, w}, {}};
    }
    if (hovered && io.MouseWheel != 0.0f) {
        const dvec2 anchor = toWorld(io.MousePos);
        vpp_ = std::clamp(vpp_ * std::pow(0.8, static_cast<double>(io.MouseWheel)), 0.25, std::ldexp(1.0, MAX_ZOOM) * 1.5);
        center_ = anchor - dvec2(io.MousePos.x - mid.x, io.MousePos.y - mid.y) * vpp_;
    }
    if (!io.WantTextInput)
        for (int i = 0; i < static_cast<int>(MapLayer::Count); ++i)
            if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_1 + i), false)) params_.layer = static_cast<MapLayer>(i);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    drawTiles(dl, p0, p1, center_, vpp_);
    refreshPois(center_, std::hypot(size.x, size.y) * 0.5 * vpp_);
    drawOverlays(dl, p0, p1, center_, vpp_, frame, true);

    // Scale bar.
    const double barM = niceLength(150.0 * vpp_ * vs);
    const float barPx = static_cast<float>(barM / vs / vpp_);
    const ImVec2 b0(p0.x + 16, p1.y - 20);
    dl->AddRectFilled(ImVec2(b0.x - 6, b0.y - 20), ImVec2(b0.x + barPx + 6, b0.y + 8), IM_COL32(0, 0, 0, 140));
    dl->AddLine(b0, ImVec2(b0.x + barPx, b0.y), IM_COL32(255, 255, 255, 255), 3.0f);
    dl->AddText(ImVec2(b0.x, b0.y - 17), IM_COL32(255, 255, 255, 255), formatMeters(barM).c_str());

    if (hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
        const dvec2 w = toWorld(io.MousePos);
        if (hoverQuery_ && hoverQuery_->done) hover_ = hoverQuery_->value, hoverQuery_ = {};
        if (!hoverQuery_ && (hover_.at != w || hover_.params.key() != params_.key()))
            hoverQuery_ = ground_.ask<Hover>(*gen_, -2.0f, [w, params = params_](const WorldGenerator& g, const std::atomic<bool>&) { return Hover{w, params, probeMap(g, params, w.x, w.y)}; }, "Kartenzeiger");
        const MapProbe& probe = hover_.probe; // a frame or two behind the pointer
        const MapSample& s = probe.surface;
        ImGui::BeginTooltip();
        ImGui::Text("x %.1f  z %.1f m", w.x * vs, w.y * vs);
        if (glm::length(hover_.at - w) > 60.0 * vpp_ || hover_.params.key() != params_.key()) {
            ImGui::TextDisabled("wird berechnet ...");
        } else {
            ImGui::Text("Hoehe %.1f m%s", s.height * vs, s.height < gen_->seaLevelVoxels() ? " (unter Wasser)" : "");
            ImGui::Text("Biom: %s%s%s", gen_->surfaceBiome(s.biome).label.c_str(), (s.flags & MapSample::VILLAGE) ? ", Dorf" : "",
                        (s.flags & MapSample::PATH) ? ", Weg" : "");
            ImGui::Text("Temperatur %.2f  Feuchte %.2f", s.temperature, s.humidity);
            ImGui::Text("Chunk %lld, %lld", static_cast<long long>(std::floor(w.x / CHUNK_SIZE)),
                        static_cast<long long>(std::floor(w.y / CHUNK_SIZE)));
            if (mapLayerUsesDepth(params_.layer)) {
                ImGui::Separator();
                ImGui::Text("Schnitt bei y %.1f m: %s", probe.sectionY * vs, caveStateLabel(probe.cave.state));
                if (probe.cave.state != CaveSample::OPEN_AIR && probe.cave.state != CaveSample::OPEN_WATER)
                    ImGui::Text("Untergrund: %s", gen_->undergroundBiomeInfo(probe.cave.underground).label.c_str());
            }
        }
        if (marker) {
            ImGui::Separator();
            std::string kind = marker->kind;
            for (const SearchTarget& t : targets_)
                if (t.kind == SearchTarget::Kind::Poi && t.name == marker->kind) kind = t.label;
            ImGui::Text("%s (%s)", marker->name.c_str(), kind.c_str());
            ImGui::TextDisabled("Klick: zu diesem Ort teleportieren");
        } else {
            ImGui::TextDisabled("Klick: hierher teleportieren");
        }
        ImGui::EndTooltip();
    }

    ImGui::SameLine();
    ImGui::BeginChild("##mappanel", ImVec2(panelW, 0));
    if (auto a = drawPanel(frame)) action = a;
    ImGui::EndChild();
    ImGui::End();
    return action;
}

std::optional<MapView::Action> MapView::draw(const Frame& frame, bool minimap) {
    VOX_PROFILE_SCOPE("Karte");
    if (poiQuery_ && poiQuery_->done) {
        viewPois_ = std::move(poiQuery_->value);
        poiQuery_ = {};
    }
    frame_++;
    missingVisible_ = 0;
    collectResults();
    std::optional<Action> action;
    if (fullscreen_) {
        if (auto a = drawFullscreen(frame)) action = a;
    } else if (minimap && minimap_) {
        drawMinimap(frame);
    }
    submitRequests();
    return action;
}

} // namespace game
