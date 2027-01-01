#include "render/CaveGlow.hpp"
#include "render/Renderer.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "core/Profiler.hpp"
#include "world/VoxelModel.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <glm/gtc/packing.hpp>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <optional>

namespace vox {

namespace {

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage,
                  VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = srcStage;
    b.srcAccessMask = srcAccess;
    b.dstStageMask = dstStage;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
}

// Orders compute passes that communicate through storage images (all images stay in GENERAL layout).
void computeBarrier(VkCommandBuffer cmd, VkPipelineStageFlags2 srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT) {
    VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    b.srcStageMask = srcStage;
    b.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    if (srcStage & VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT) b.srcAccessMask |= VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    b.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
}

constexpr uint32_t BINDING_COUNT = 43;
constexpr VkExtent2D TRANSMITTANCE_LUT_SIZE{256, 64}; // must match atmosphere.glsl
constexpr VkExtent2D SKY_VIEW_LUT_SIZE{192, 108};
constexpr VkExtent2D SUN_SHADOW_SIZE{512, 512};
constexpr VkExtent2D PRECIP_MAP_SIZE{512, 512}; // must match weather.glsl
constexpr VkExtent2D CANOPY_MAP_SIZE{512, 512}; // must match litter.glsl (D-R15)
constexpr double GRASS_WAVE_PERIOD = 64.0;       // m, must match trace.glsl (D-R17)
constexpr float SUN_HISTORY_ANGLE = 0.052f;       // rad (3 deg) the sun may move over the averaged frames (D-R22)
constexpr float CANOPY_TEXEL = 0.5f;             // m per canopy map texel (512 x 0.5 m = 256 m)
constexpr VkExtent2D INTERACTION_SIZE{256, 256}; // must match weather.glsl (D-W8)
constexpr VkExtent2D CLOUD_MAP_SIZE{1536, 768};  // must match atmosphere.glsl (D-W12; whole sphere D-W21)
constexpr VkExtent2D SNOW_MAP_SIZE{1024, 1024};  // must match snow.glsl (D-R6)
constexpr VkExtent2D SNOW_MAX_SIZE{144, 128};    // 128^2 cells of 8^2 columns + 16^2 cells of 64^2 columns

// Halton sequence value (base 2 or 3) for TAA jitter.
float halton(u32 index, u32 base) {
    float f = 1.0f, r = 0.0f;
    for (; index > 0; index /= base) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(index % base);
    }
    return r;
}

void checkImGuiVk(VkResult r) {
    if (r != VK_SUCCESS) log::error("ImGui Vulkan error {}", static_cast<int>(r));
}

} // namespace

void Renderer::init(VulkanContext& vk, SDL_Window* window, GpuWorld& world, const RenderSettings& settings) {
    vk_ = &vk;
    window_ = window;
    world_ = &world;
    settings_ = settings;
    timestampPeriod_ = vk.properties.limits.timestampPeriod;

    for (Frame& f : frames_) {
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = vk.queueFamily;
        VK_CHECK(vkCreateCommandPool(vk.device, &pci, nullptr, &f.pool));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = f.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(vk.device, &ai, &f.cmd));
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VK_CHECK(vkCreateFence(vk.device, &fci, nullptr, &f.fence));
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(vk.device, &sci, nullptr, &f.imageAvailable));
        f.uniforms = vk.createBuffer(sizeof(FrameUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true, "frame.uniforms");
        f.atmosphere = vk.createBuffer(sizeof(AtmosphereUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true, "frame.atmosphere");
        f.plumes = vk.createBuffer(sizeof(vec4) * 3 + sizeof(u32) * SandPlumes::WORDS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "frame.plumes");
        std::memset(f.plumes.mapped, 0, sizeof(vec4) * 3);
        f.rivers = vk.createBuffer(sizeof(vec4) + sizeof(u32) * RiverFlow::SIZE * RiverFlow::SIZE, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "frame.rivers");
        std::memset(f.rivers.mapped, 0, sizeof(vec4));
        f.glow = vk.createBuffer(sizeof(u32) * CaveGlow::CELLS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "frame.glow");
        std::memset(f.glow.mapped, 0, sizeof(u32) * CaveGlow::CELLS);
        f.surf = vk.createBuffer(sizeof(vec4) * 3 + sizeof(u32) * Surf::WORDS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "frame.surf");
        std::memset(f.surf.mapped, 0, sizeof(vec4) * 2);
        f.trees = vk.createBuffer(sizeof(vec4) * TreeWind::MAP_VALUES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "frame.trees");
        f.portal = vk.createBuffer(sizeof(u32) * 2 * (FarView::NEAR * FarView::NEAR + FarView::FAR * FarView::FAR),
                                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "frame.portal");
        f.farStaging = vk.createBuffer(sizeof(u32) * FarRing::WORDS, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, "frame.farfield");
        f.lights = vk.createBuffer(sizeof(GpuLight) * MAX_LIGHTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "frame.lights");
        f.instances = vk.createBuffer(sizeof(VoxelInstanceGpu) * MAX_INSTANCES +
                                          sizeof(vec4) * 2 * (MAX_INSTANCES / INSTANCE_GROUP) * 2,
                                      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "frame.instances");
        VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qci.queryCount = PASS_COUNT + 1;
        VK_CHECK(vkCreateQueryPool(vk.device, &qci, nullptr, &f.timestamps));
    }
    if constexpr (prof::TRACY_BUILT) {
        // Tracy GPU zones (D-T6): a timestamp written right now aligns the GPU clock with the CPU clock.
        const VkQueryPool pool = frames_[0].timestamps;
        vk.immediateSubmit([&](VkCommandBuffer cmd) {
            vkCmdResetQueryPool(cmd, pool, 0, 1);
            vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, 0);
        });
        uint64_t tick = 0;
        if (vkGetQueryPoolResults(vk.device, pool, 0, 1, sizeof(tick), &tick, sizeof(tick),
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS)
            prof::gpuTimelineStart(static_cast<int64_t>(tick), timestampPeriod_);
    }

    farBuffer_ = vk.createBuffer(sizeof(u32) * FarRing::WORDS * FarField::RINGS,
                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false, "farfield");
    glowBuffer_ = vk.createBuffer(sizeof(u32) * 2 * CaveGlow::CELLS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, "cave.glow");
    exposureBuffer_ = vk.createBuffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, "exposure");
    // Season keys per material (D-R11), host visible; filled by setMaterialSeasons.
    seasonBuffer_ = vk.createBuffer(MAX_SEASON_MATERIALS * sizeof(GpuSeason), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true,
                                    "material.seasons");
    std::memset(seasonBuffer_.mapped, 0, MAX_SEASON_MATERIALS * sizeof(GpuSeason));
    seasonsDirty_ = true;
    std::memset(exposureBuffer_.mapped, 0, 16);
    static_cast<float*>(exposureBuffer_.mapped)[0] = 1.0f;
    vmaFlushAllocation(vk.allocator, exposureBuffer_.allocation, 0, VK_WHOLE_SIZE);

    createSwapchain();
    createTarget();
    createLuts();
    createPipelines();
    uploadVoxelModels();
    writeDescriptors();
    initImGui();
}

void Renderer::shutdown() {
    if (!vk_) return;
    vkDeviceWaitIdle(vk_->device);
    ImGui_ImplVulkan_Shutdown();
    for (Frame& f : frames_) {
        vkDestroyQueryPool(vk_->device, f.timestamps, nullptr);
        vk_->destroyBuffer(f.uniforms);
        vk_->destroyBuffer(f.atmosphere);
        vk_->destroyBuffer(f.trees);
        vk_->destroyBuffer(f.plumes);
        vk_->destroyBuffer(f.rivers);
        vk_->destroyBuffer(f.glow);
        vk_->destroyBuffer(f.surf);
        vk_->destroyBuffer(f.portal);
        vk_->destroyBuffer(f.farStaging);
        vk_->destroyBuffer(f.lights);
        vk_->destroyBuffer(f.instances);
        vkDestroySemaphore(vk_->device, f.imageAvailable, nullptr);
        vkDestroyFence(vk_->device, f.fence, nullptr);
        vkDestroyCommandPool(vk_->device, f.pool, nullptr);
    }
    for (VkPipeline p :
         {raymarchPipeline_, indirectPipeline_, temporalPipeline_, exposurePipeline_, compositePipeline_, taaPipeline_, bloomPipeline_,
          skyTransmittancePipeline_, skyViewPipeline_, volumetricPipeline_, sunShadowPipeline_, precipMapPipeline_,
          interactionPipeline_, cloudsPipeline_, cloudsAdvectPipeline_, snowDriftPipeline_, snowSurfacePipeline_, snowMaxPipeline_, canopyMapPipeline_, farPipeline_, glowPipeline_})
        vkDestroyPipeline(vk_->device, p, nullptr);
    vk_->destroyBuffer(exposureBuffer_);
    vk_->destroyBuffer(farBuffer_);
    vk_->destroyBuffer(glowBuffer_);
    vk_->destroyBuffer(seasonBuffer_);
    vk_->destroyBuffer(modelBuffer_);
    for (ModelBank& b : modelBanks_) vk_->destroyBuffer(b.staging);
    vkDestroyPipelineLayout(vk_->device, pipelineLayout_, nullptr);
    vkDestroyDescriptorPool(vk_->device, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(vk_->device, setLayout_, nullptr);
    destroyTargets();
    vk_->destroyImage(transmittanceLut_);
    vk_->destroyImage(skyViewLut_);
    vk_->destroyImage(sunShadowMap_);
    vk_->destroyImage(precipMap_);
    vk_->destroyImage(snowDriftMap_);
    vk_->destroyImage(snowGround_);
    vk_->destroyImage(canopyMap_);
    vk_->destroyImage(snowSurface_);
    vk_->destroyImage(snowMax_);
    vk_->destroyImage(interactionMap_);
    for (Image& img : cloudMap_) vk_->destroyImage(img);
    vk_->destroyBuffer(screenshotBuffer_);
    destroySwapchain();
    vk_ = nullptr;
}

void Renderer::createSwapchain() {
    VkSurfaceCapabilitiesKHR caps;
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk_->physicalDevice, vk_->surface, &caps));
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk_->physicalDevice, vk_->surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk_->physicalDevice, vk_->surface, &count, formats.data());
    VkSurfaceFormatKHR chosen = formats[0];
    for (const auto& f : formats)
        if ((f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    swapFormat_ = chosen.format;

    vkGetPhysicalDeviceSurfacePresentModesKHR(vk_->physicalDevice, vk_->surface, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(vk_->physicalDevice, vk_->surface, &count, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!settings_.vsync) {
        if (std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_MAILBOX_KHR) != modes.end()) mode = VK_PRESENT_MODE_MAILBOX_KHR;
        else if (std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_IMMEDIATE_KHR) != modes.end())
            mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }

    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    swapExtent_ = caps.currentExtent;
    if (swapExtent_.width == UINT32_MAX) {
        swapExtent_.width = std::clamp(static_cast<uint32_t>(w), caps.minImageExtent.width, caps.maxImageExtent.width);
        swapExtent_.height = std::clamp(static_cast<uint32_t>(h), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    uint32_t imageCount = std::max(caps.minImageCount + 1, 3u);
    if (caps.maxImageCount > 0) imageCount = std::min(imageCount, caps.maxImageCount);

    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = vk_->surface;
    sci.minImageCount = imageCount;
    sci.imageFormat = chosen.format;
    sci.imageColorSpace = chosen.colorSpace;
    sci.imageExtent = swapExtent_;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    swapchainReadable_ = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    if (swapchainReadable_) sci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT; // UI screenshots
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = mode;
    sci.clipped = VK_TRUE;
    VK_CHECK(vkCreateSwapchainKHR(vk_->device, &sci, nullptr, &swapchain_));

    vkGetSwapchainImagesKHR(vk_->device, swapchain_, &count, nullptr);
    swapImages_.resize(count);
    vkGetSwapchainImagesKHR(vk_->device, swapchain_, &count, swapImages_.data());
    for (VkImage img : swapImages_) {
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = img;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = swapFormat_;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView view;
        VK_CHECK(vkCreateImageView(vk_->device, &vci, nullptr, &view));
        swapViews_.push_back(view);
        VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore sem;
        VK_CHECK(vkCreateSemaphore(vk_->device, &semInfo, nullptr, &sem));
        renderFinished_.push_back(sem);
    }
}

void Renderer::destroySwapchain() {
    for (VkImageView v : swapViews_) vkDestroyImageView(vk_->device, v, nullptr);
    for (VkSemaphore s : renderFinished_) vkDestroySemaphore(vk_->device, s, nullptr);
    swapViews_.clear();
    renderFinished_.clear();
    swapImages_.clear();
    if (swapchain_) vkDestroySwapchainKHR(vk_->device, swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
}

void Renderer::createTarget() {
    const VkExtent2D extent{std::max(1u, static_cast<uint32_t>(swapExtent_.width * settings_.renderScale)),
                            std::max(1u, static_cast<uint32_t>(swapExtent_.height * settings_.renderScale))};
    target_ = vk_->createImage2D(extent, VK_FORMAT_R16G16B16A16_SFLOAT,
                                 VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, "render.target");
    constexpr VkImageUsageFlags storage = VK_IMAGE_USAGE_STORAGE_BIT;
    for (int i = 0; i < 2; ++i) {
        gPos_[i] = vk_->createImage2D(extent, VK_FORMAT_R32G32B32A32_SFLOAT, storage, "gbuffer.pos");
        history_[i] = vk_->createImage2D(extent, VK_FORMAT_R16G16B16A16_SFLOAT, storage, "light.history");
    }
    gAlbedo_ = vk_->createImage2D(extent, VK_FORMAT_R16G16B16A16_SFLOAT, storage, "gbuffer.albedo");
    gDirect_ = vk_->createImage2D(extent, VK_FORMAT_R16G16B16A16_SFLOAT, storage, "gbuffer.direct");
    gLight_ = vk_->createImage2D(extent, VK_FORMAT_R16G16B16A16_SFLOAT, storage, "gbuffer.light");
    gColor_ = vk_->createImage2D(extent, VK_FORMAT_R16G16B16A16_SFLOAT, storage, "color.ldr");
    gIndirect_ = vk_->createImage2D({(extent.width + 1) / 2, (extent.height + 1) / 2}, VK_FORMAT_R16G16B16A16_SFLOAT, storage,
                                    "light.indirect");
    bloomLevels_ = vk_->createImage2D({(extent.width + 1) / 2 + (extent.width + 3) / 4, (extent.height + 1) / 2 + 16}, VK_FORMAT_R16G16B16A16_SFLOAT,
                                      storage, "bloom.levels");
    for (Image& img : colorHistory_) img = vk_->createImage2D(extent, VK_FORMAT_R16G16B16A16_SFLOAT, storage, "color.history");
    for (Image& img : volume_)
        img = vk_->createImage2D({(extent.width + 1) / 2, (extent.height + 1) / 2}, VK_FORMAT_R16G16B16A16_SFLOAT, storage,
                                 "volume.light");
    vk_->immediateSubmit([&](VkCommandBuffer cmd) {
        for (VkImage img : {target_.image, gPos_[0].image, gPos_[1].image, history_[0].image, history_[1].image,
                            gAlbedo_.image, gDirect_.image, gLight_.image, gColor_.image, colorHistory_[0].image,
                            colorHistory_[1].image, gIndirect_.image, volume_[0].image, volume_[1].image, bloomLevels_.image})
            imageBarrier(cmd, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                         VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    });
    historyValid_ = false;
}

void Renderer::createLuts() {
    transmittanceLut_ = vk_->createImage2D(TRANSMITTANCE_LUT_SIZE, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT,
                                           "sky.transmittance");
    skyViewLut_ = vk_->createImage2D(SKY_VIEW_LUT_SIZE, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT, "sky.view");
    sunShadowMap_ = vk_->createImage2D(SUN_SHADOW_SIZE, VK_FORMAT_R32G32B32A32_SFLOAT,
                                       VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, "sun.shadow");
    precipMap_ = vk_->createImage2D(PRECIP_MAP_SIZE, VK_FORMAT_R32G32B32A32_SFLOAT,
                                    VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, "precip.map");
    interactionMap_ = vk_->createImage2D(INTERACTION_SIZE, VK_FORMAT_R16G16B16A16_SFLOAT,
                                         VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, "interaction.map");
    for (Image& img : cloudMap_)
        img = vk_->createImage2D(CLOUD_MAP_SIZE, VK_FORMAT_R16G16B16A16_SFLOAT,
                                 VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, "cloud.map");
    snowDriftMap_ = vk_->createImage2D(PRECIP_MAP_SIZE, VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, "snow.drift");
    snowGround_ = vk_->createImage2D(SNOW_MAP_SIZE, VK_FORMAT_R32G32_SFLOAT,
                                     VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, "snow.ground");
    canopyMap_ = vk_->createImage2D(CANOPY_MAP_SIZE, VK_FORMAT_R32G32_UINT,
                                    VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, "canopy.map");
    snowSurface_ = vk_->createImage2D(SNOW_MAP_SIZE, VK_FORMAT_R32G32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT, "snow.surface");
    snowMax_ = vk_->createImage2D(SNOW_MAX_SIZE, VK_FORMAT_R32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT, "snow.max");
    vk_->immediateSubmit([&](VkCommandBuffer cmd) {
        for (VkImage img : {transmittanceLut_.image, skyViewLut_.image, snowSurface_.image, snowMax_.image})
            imageBarrier(cmd, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                         VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        // The shadow and precipitation maps are read before all their texels were traced: clear them to
        // "not traced" (w = 0).
        const VkClearColorValue zero{};
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        for (VkImage img : {sunShadowMap_.image, precipMap_.image, interactionMap_.image, cloudMap_[0].image,
                            cloudMap_[1].image, snowGround_.image, snowDriftMap_.image, canopyMap_.image}) {
            imageBarrier(cmd, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                         VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
            imageBarrier(cmd, img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_CLEAR_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                         VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        }
    });
}

void Renderer::destroyTargets() {
    vk_->destroyImage(target_);
    for (Image& img : gPos_) vk_->destroyImage(img);
    for (Image& img : history_) vk_->destroyImage(img);
    vk_->destroyImage(gAlbedo_);
    vk_->destroyImage(gDirect_);
    vk_->destroyImage(gLight_);
    vk_->destroyImage(gColor_);
    vk_->destroyImage(gIndirect_);
    vk_->destroyImage(bloomLevels_);
    for (Image& img : colorHistory_) vk_->destroyImage(img);
    for (Image& img : volume_) vk_->destroyImage(img);
}

void Renderer::createPipelines() {
    // One layout for all passes: 0 output image, 1 uniforms, 2-5 world buffers, 6-10 lighting G-buffer,
    // 11 exposure state, 12 color before TAA, 13 TAA history, 14 indirect light (half resolution),
    // 15 atmosphere uniforms, 16/17 transmittance / sky view LUT, 18 volumetric light (half resolution, ping-pong),
    // 19 sun shadow map.
    // 20 brick occupancy, 21 precipitation map.
    VkDescriptorSetLayoutBinding bindings[BINDING_COUNT]{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    for (uint32_t i = 2; i < 6; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[4].descriptorCount = GpuWorld::MAX_BRICK_POOLS;
    bindings[6] = {6, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    for (uint32_t i = 7; i < 10; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[10] = {10, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[11] = {11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[12] = {12, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[13] = {13, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[14] = {14, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[15] = {15, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[16] = {16, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[17] = {17, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[18] = {18, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[19] = {19, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[20] = {20, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[21] = {21, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[22] = {22, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[23] = {23, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[24] = {24, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[25] = {25, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[26] = {26, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // interaction (D-W8)
    bindings[27] = {27, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // clouds (D-W12)
    // 28-30 snow height field (D-R6): ground, surface, maxima.
    for (uint32_t i = 28; i < 31; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[31] = {31, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // season colors (D-R11)
    bindings[32] = {32, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // canopy map (D-R15)
    bindings[33] = {33, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // tree map (D-R18)
    bindings[34] = {34, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // portal view (D-R24)
    bindings[35] = {35, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // far field (D-R27)
    bindings[36] = {36, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // snowdrifts (D-W48)
    bindings[37] = {37, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // sand on the crests of dunes (D-G52)
    bindings[38] = {38, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // surf (D-R33)
    bindings[39] = {39, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // current of the rivers (D-W52)
    bindings[40] = {40, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // glow around bright spots (D-R37)
    for (uint32_t i : {41u, 42u}) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; // light in the air of caves (D-H39)
    VkDescriptorSetLayoutCreateInfo lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    lci.bindingCount = BINDING_COUNT;
    lci.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(vk_->device, &lci, nullptr, &setLayout_));

    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 28 * FRAMES},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 * FRAMES},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, (19 + GpuWorld::MAX_BRICK_POOLS) * FRAMES}};
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpci.maxSets = FRAMES;
    dpci.poolSizeCount = 3;
    dpci.pPoolSizes = sizes;
    VK_CHECK(vkCreateDescriptorPool(vk_->device, &dpci, nullptr, &descriptorPool_));
    for (Frame& f : frames_) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = descriptorPool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &setLayout_;
        VK_CHECK(vkAllocateDescriptorSets(vk_->device, &ai, &f.set));
    }

    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &setLayout_;
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, 2 * sizeof(int32_t)}; // step of bloom.comp
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(vk_->device, &plci, nullptr, &pipelineLayout_));

    auto create = [&](const char* file) {
        VkShaderModule module = vk_->loadShader(paths::shaderDir() / file);
        VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cpci.stage.module = module;
        cpci.stage.pName = "main";
        // Specialization: number of brick pools in use (shaders/common.glsl, BRICK_POOL_COUNT).
        const int32_t poolCount = world_->brickPoolCount();
        const VkSpecializationMapEntry entry{0, 0, sizeof(int32_t)};
        const VkSpecializationInfo spec{1, &entry, sizeof(int32_t), &poolCount};
        cpci.stage.pSpecializationInfo = &spec;
        cpci.layout = pipelineLayout_;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VK_CHECK(vkCreateComputePipelines(vk_->device, VK_NULL_HANDLE, 1, &cpci, nullptr, &pipeline));
        vkDestroyShaderModule(vk_->device, module, nullptr);
        return pipeline;
    };
    raymarchPipeline_ = create("raymarch.comp.spv");
    farPipeline_ = create("farfield.comp.spv");
    temporalPipeline_ = create("temporal.comp.spv");
    exposurePipeline_ = create("exposure.comp.spv");
    compositePipeline_ = create("composite.comp.spv");
    taaPipeline_ = create("taa.comp.spv");
    bloomPipeline_ = create("bloom.comp.spv");
    indirectPipeline_ = create("indirect.comp.spv");
    skyTransmittancePipeline_ = create("sky_transmittance.comp.spv");
    skyViewPipeline_ = create("sky_view.comp.spv");
    volumetricPipeline_ = create("volumetric.comp.spv");
    glowPipeline_ = create("glow.comp.spv");
    sunShadowPipeline_ = create("sun_shadow.comp.spv");
    precipMapPipeline_ = create("precip_map.comp.spv");
    interactionPipeline_ = create("interaction.comp.spv");
    cloudsPipeline_ = create("clouds.comp.spv");
    snowDriftPipeline_ = create("snow_drift.comp.spv");
    snowSurfacePipeline_ = create("snow_surface.comp.spv");
    snowMaxPipeline_ = create("snow_max.comp.spv");
    canopyMapPipeline_ = create("canopy_map.comp.spv");
    cloudsAdvectPipeline_ = create("clouds_advect.comp.spv");
}

// The emissive boxes on the GPU (level 0 and coarser levels outside the finer boxes, D-R8) that contribute most at the
// camera (D-R2): brightness times
// surface over squared distance. Indirect rays skip the emission of exactly these boxes (trace.glsl), so any
// subset is consistent; caves full of small crystals below a village do not push its lamps out of the list.
void Renderer::selectLights(FrameUniforms& u, Frame& f) {
    lightCount_ = 0;
    u.lights = vec4(0.0f, 0.0f, 0.0f, leafLight);
    u.shaftLook = vec4(u.shaftLook.x, bloom, bloomThreshold, bloomSpread);
    const std::vector<GpuWorld::LightBox> all = world_->lights();
    if (!lightSampling || all.empty()) return;
    // Render-relative coordinates from the low 32 bits (the origin in the uniforms is truncated the same way).
    auto rel = [&](const i64vec3& a) {
        return vec3(static_cast<float>(static_cast<i32>(static_cast<u32>(a.x) - static_cast<u32>(u.origin.x))),
                    static_cast<float>(static_cast<i32>(static_cast<u32>(a.y) - static_cast<u32>(u.origin.y))),
                    static_cast<float>(static_cast<i32>(static_cast<u32>(a.z) - static_cast<u32>(u.origin.z))));
    };
    const vec3 cam = vec3(u.camPos);
    const std::vector<GpuMaterial>& mats = world_->materialTable();
    struct Candidate {
        float score, lum;
        vec3 lo, hi;
        MaterialId material;
    };
    std::vector<Candidate> c;
    c.reserve(all.size());
    const float soft = 1.0f / (u.camPos.w * u.camPos.w); // 1 m^2 in level-0 voxels
    for (const GpuWorld::LightBox& l : all) {
        const vec3 lo = rel(l.min), hi = rel(l.max);
        const vec3 d = glm::max(glm::max(lo - cam, cam - hi), vec3(0.0f));
        const vec3 e = hi - lo;
        const GpuMaterial& m = mats[std::min<size_t>(l.material, mats.size() - 1)];
        const float lum = (0.2126f * m.color.r + 0.7152f * m.color.g + 0.0722f * m.color.b) * m.params.x;
        if (lum < 1e-4f) continue; // glows only at night (D-W33)
        const float area = e.x * e.y + e.y * e.z + e.x * e.z;
        c.push_back({lum * area / (glm::dot(d, d) + soft), lum, lo, hi, l.material});
    }
    const size_t n = std::min<size_t>(c.size(), MAX_LIGHTS);
    std::partial_sort(c.begin(), c.begin() + static_cast<std::ptrdiff_t>(n), c.end(),
                      [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    auto* out = static_cast<GpuLight*>(f.lights.mapped);
    for (size_t i = 0; i < n; ++i)
        out[lightCount_++] = {vec4(c[i].lo, static_cast<float>(c[i].material)), vec4(c[i].hi, c[i].lum)};
    // Lights whose selection weight at a point stays below lightThreshold x the adapted scene luminance are left to the
    // indirect ray there (trace.glsl, lightHandled).
    u.lights = vec4(static_cast<float>(lightCount_), lightThreshold, lightBounce ? 1.0f : 0.0f, leafLight);
}

u32 Renderer::registerVoxelModel(const VoxelModel& model) {
    const ivec3 size = model.size();
    if (modelInfos_.size() >= MAX_INSTANCE_MODELS) throw std::runtime_error("registerVoxelModel: too many models");
    if (glm::any(glm::greaterThan(size, ivec3(MAX_MODEL_SIZE))) || glm::any(glm::lessThan(size, ivec3(1))))
        throw std::runtime_error(std::format("registerVoxelModel: size {}x{}x{} outside 1..{}", size.x, size.y, size.z,
                                             MAX_MODEL_SIZE));
    const u32 offset = static_cast<u32>(modelWords_.size());
    const size_t count = static_cast<size_t>(size.x) * size.y * size.z;
    modelWords_.resize(offset + (count + 1) / 2, 0u);
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x) {
                const size_t i = x + static_cast<size_t>(y) * size.x + static_cast<size_t>(z) * size.x * size.y;
                modelWords_[offset + i / 2] |= static_cast<u32>(model.get(x, y, z)) << (16 * (i & 1));
            }
    modelInfos_.push_back({uvec4(uvec3(size), offset)});
    modelAnchors_.push_back(model.anchor());
    modelsDirty_ = true;
    return static_cast<u32>(modelInfos_.size() - 1);
}

u32 Renderer::reserveVoxelModels(u32 slots, size_t words) {
    if (modelInfos_.size() + slots > MAX_INSTANCE_MODELS) throw std::runtime_error("reserveVoxelModels: too many models");
    ModelBank b;
    b.first = static_cast<u32>(modelInfos_.size()), b.slots = slots, b.words = words;
    b.offset = static_cast<u32>(modelWords_.size());
    modelWords_.resize(modelWords_.size() + words, 0u);
    modelInfos_.resize(modelInfos_.size() + slots, {uvec4(1, 1, 1, b.offset)});
    modelAnchors_.resize(modelInfos_.size(), ivec3(0));
    b.staging = vk_->createBuffer(sizeof(VoxelModelInfoGpu) * slots + words * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, "instances.staging");
    modelBanks_.push_back(b);
    modelsDirty_ = true;
    return b.first;
}

bool Renderer::setReservedModels(u32 bank, std::span<const PackedModel> models) {
    const auto it = std::find_if(modelBanks_.begin(), modelBanks_.end(), [&](const ModelBank& b) { return b.first == bank; });
    if (it == modelBanks_.end()) return false;
    ModelBank& b = *it;
    size_t words = 0;
    for (const PackedModel& m : models) words += m.words.size();
    if (models.size() > b.slots || words > b.words || b.dirty || frameCounter_ < b.free) return false;
    u32 offset = b.offset;
    for (size_t i = 0; i < models.size(); ++i) {
        std::copy(models[i].words.begin(), models[i].words.end(), modelWords_.begin() + offset);
        modelInfos_[b.first + i] = {uvec4(uvec3(models[i].size), offset)};
        modelAnchors_[b.first + i] = models[i].anchor;
        offset += static_cast<u32>(models[i].words.size());
    }
    const size_t header = sizeof(VoxelModelInfoGpu) * b.slots;
    std::memcpy(b.staging.mapped, &modelInfos_[b.first], header);
    std::memcpy(static_cast<u8*>(b.staging.mapped) + header, &modelWords_[b.offset], words * 4);
    b.used = words, b.dirty = true;
    return true;
}

// Copies the reserved models at the start of a frame; nothing draws the old ones any more, but a barrier orders the frames.
void Renderer::recordReservedModels(VkCommandBuffer cmd) {
    if (std::none_of(modelBanks_.begin(), modelBanks_.end(), [](const ModelBank& b) { return b.dirty; })) return;
    const auto barrier = [&](VkPipelineStageFlags2 from, VkAccessFlags2 wrote, VkPipelineStageFlags2 to, VkAccessFlags2 reads) {
        VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        b.srcStageMask = from, b.srcAccessMask = wrote, b.dstStageMask = to, b.dstAccessMask = reads;
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1, d.pMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cmd, &d);
    };
    barrier(VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    for (ModelBank& b : modelBanks_) {
        if (!b.dirty) continue;
        const size_t header = sizeof(VoxelModelInfoGpu) * b.slots;
        const VkBufferCopy c[2] = {{0, sizeof(VoxelModelInfoGpu) * b.first, header},
                                   {header, sizeof(VoxelModelInfoGpu) * MAX_INSTANCE_MODELS + size_t(b.offset) * 4, std::max<size_t>(b.used, 1) * 4}};
        vkCmdCopyBuffer(cmd, b.staging.buffer, modelBuffer_.buffer, 2, c);
        b.dirty = false, b.free = frameCounter_ + 4;
    }
    barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
}

// Model buffer: MAX_INSTANCE_MODELS headers, then the voxel words of all models.
void Renderer::uploadVoxelModels() {
    if (modelBuffer_.buffer) vk_->destroyBuffer(modelBuffer_);
    const size_t headerBytes = sizeof(VoxelModelInfoGpu) * MAX_INSTANCE_MODELS;
    const size_t bytes = headerBytes + std::max<size_t>(modelWords_.size(), 4) * 4;
    modelBuffer_ = vk_->createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false,
                                     "instances.models");
    Buffer upload = vk_->createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, "upload");
    std::memset(upload.mapped, 0, bytes);
    std::memcpy(upload.mapped, modelInfos_.data(), modelInfos_.size() * sizeof(VoxelModelInfoGpu));
    std::memcpy(static_cast<u8*>(upload.mapped) + headerBytes, modelWords_.data(), modelWords_.size() * 4);
    vk_->immediateSubmit([&](VkCommandBuffer cmd) {
        VkBufferCopy c{0, 0, bytes};
        vkCmdCopyBuffer(cmd, upload.buffer, modelBuffer_.buffer, 1, &c);
    });
    vk_->destroyBuffer(upload);
    modelsDirty_ = false;
}

// Instances for this frame (D-R3): nearest MAX_INSTANCES, affine maps relative to the render origin, last frame's
// transform of the same id for reprojection.
void Renderer::prepareInstances(FrameUniforms& u, Frame& f) {
    instanceCount_ = 0;
    u.instances = vec4(0.0f);
    if (instances_.empty() || modelInfos_.empty()) return;
    // Absolute level-0 coordinates -> render-relative, from the low 32 bits like the uniforms' origin.
    auto rel = [&](const dvec3& a) {
        dvec3 r;
        for (int k = 0; k < 3; ++k) {
            const double fl = std::floor(a[k]);
            const i32 d = static_cast<i32>(static_cast<u32>(static_cast<i64>(fl)) - static_cast<u32>(u.origin[k]));
            r[k] = static_cast<double>(d) + (a[k] - fl);
        }
        return vec3(r);
    };
    const vec3 cam = vec3(u.camPos);
    std::vector<std::pair<float, const VoxelInstance*>> order;
    order.reserve(instances_.size());
    for (const VoxelInstance& in : instances_) {
        if (in.model >= modelInfos_.size() || in.scale <= 0.0f) continue;
        const vec3 d = rel(in.pos) - cam;
        order.push_back({glm::dot(d, d), &in});
    }
    const size_t n = std::min<size_t>(order.size(), MAX_INSTANCES);
    std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(n), order.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
    auto modelToWorld = [&](const dvec3& pos, const glm::quat& rot, float scale, u32 model, glm::mat3& m, vec3& t) {
        m = glm::mat3_cast(glm::normalize(rot)) * scale;
        t = rel(pos) - m * vec3(modelAnchors_[model]);
    };
    auto rows = [](const glm::mat3& m, const vec3& t, vec4* out) {
        for (int r = 0; r < 3; ++r) out[r] = vec4(m[0][r], m[1][r], m[2][r], t[r]);
    };
    // Spatial order (Morton code of 2-m cells) so that groups of INSTANCE_GROUP neighbors get tight bounds.
    auto morton = [&](const VoxelInstance* in) {
        const vec3 c = (rel(in->pos) - cam) * (u.camPos.w * 0.5f) + vec3(512.0f);
        u32 code = 0;
        for (int b = 0; b < 10; ++b)
            for (int k = 0; k < 3; ++k)
                code |= ((static_cast<u32>(std::clamp(c[k], 0.0f, 1023.0f)) >> b) & 1u) << (3 * b + k);
        return code;
    };
    std::vector<std::pair<u32, const VoxelInstance*>> spatial(n);
    for (size_t i = 0; i < n; ++i) spatial[i] = {morton(order[i].second), order[i].second};
    std::sort(spatial.begin(), spatial.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < n; ++i) order[i].second = spatial[i].second;
    auto* out = static_cast<VoxelInstanceGpu*>(f.instances.mapped);
    auto* groups = reinterpret_cast<vec4*>(out + MAX_INSTANCES);
    for (size_t i = 0; i < n; ++i) {
        const VoxelInstance& in = *order[i].second;
        VoxelInstanceGpu g{};
        glm::mat3 m;
        vec3 t;
        modelToWorld(in.pos, in.rot, in.scale, in.model, m, t);
        rows(m, t, g.modelToWorld);
        const glm::mat3 inv = glm::inverse(m);
        rows(inv, -(inv * t), g.worldToModel);
        const auto prev = prevInstances_.find(in.id);
        if (prev != prevInstances_.end() && prev->second.model == in.model && prev->second.frame + 1 == frameCounter_) {
            glm::mat3 pm;
            vec3 pt;
            modelToWorld(prev->second.pos, prev->second.rot, prev->second.scale, in.model, pm, pt);
            rows(pm, pt, g.prevModelToWorld);
        } else {
            rows(m, t, g.prevModelToWorld);
        }
        // World bounds: the 8 corners of the model box.
        const vec3 size = vec3(ivec3(modelInfos_[in.model].info));
        vec3 lo(1e30f), hi(-1e30f);
        for (int c = 0; c < 8; ++c) {
            const vec3 corner = vec3(c & 1 ? size.x : 0.0f, c & 2 ? size.y : 0.0f, c & 4 ? size.z : 0.0f);
            const vec3 w = m * corner + t;
            lo = glm::min(lo, w);
            hi = glm::max(hi, w);
        }
        g.boxMin = vec4(lo, static_cast<float>(in.model));
        const float id = static_cast<float>(in.id & 0xFFFFFFu); // exact in a float, also as -1 - id
        g.boxMax = vec4(hi, in.weathered ? -1.0f - id : id);
        out[instanceCount_++] = g;
        const size_t gi = i / INSTANCE_GROUP;
        if (i % INSTANCE_GROUP == 0) groups[2 * gi] = vec4(lo, 0.0f), groups[2 * gi + 1] = vec4(hi, 0.0f);
        groups[2 * gi] = glm::min(groups[2 * gi], vec4(lo, 0.0f));
        groups[2 * gi + 1] = glm::max(groups[2 * gi + 1], vec4(hi, 0.0f));
        // Super group: INSTANCE_GROUP groups.
        const size_t si = 2 * (MAX_INSTANCES / INSTANCE_GROUP) + 2 * (gi / INSTANCE_GROUP);
        if (i % (INSTANCE_GROUP * INSTANCE_GROUP) == 0) groups[si] = vec4(lo, 0.0f), groups[si + 1] = vec4(hi, 0.0f);
        groups[si] = glm::min(groups[si], vec4(lo, 0.0f));
        groups[si + 1] = glm::max(groups[si + 1], vec4(hi, 0.0f));
    }
    for (size_t i = 0; i < n; ++i) {
        const VoxelInstance& in = *order[i].second;
        prevInstances_[in.id] = {in.pos, in.rot, in.scale, in.model, frameCounter_};
    }
    std::erase_if(prevInstances_, [&](const auto& e) { return e.second.frame + 2 < frameCounter_; });
    u.instances = vec4(static_cast<float>(instanceCount_),
                       static_cast<float>((instanceCount_ + INSTANCE_GROUP - 1) / INSTANCE_GROUP), 0.0f, 0.0f);
}

void Renderer::writeDescriptors() {
    auto info = [](const Image& img) { return VkDescriptorImageInfo{VK_NULL_HANDLE, img.view, VK_IMAGE_LAYOUT_GENERAL}; };
    for (Frame& f : frames_) {
        const VkDescriptorImageInfo target = info(target_);
        const VkDescriptorImageInfo pos[2] = {info(gPos_[0]), info(gPos_[1])};
        const VkDescriptorImageInfo albedo = info(gAlbedo_), direct = info(gDirect_), light = info(gLight_);
        const VkDescriptorImageInfo hist[2] = {info(history_[0]), info(history_[1])};
        VkDescriptorBufferInfo ubo{f.uniforms.buffer, 0, sizeof(FrameUniforms)};
        VkDescriptorBufferInfo bufs[4] = {{world_->gridBuffer().buffer, 0, VK_WHOLE_SIZE},
                                          {world_->recordBuffer().buffer, 0, VK_WHOLE_SIZE},
                                          {VK_NULL_HANDLE, 0, VK_WHOLE_SIZE},
                                          {world_->materialBuffer().buffer, 0, VK_WHOLE_SIZE}};
        std::array<VkDescriptorBufferInfo, GpuWorld::MAX_BRICK_POOLS> pools{};
        for (int i = 0; i < GpuWorld::MAX_BRICK_POOLS; ++i)
            pools[i] = {world_->brickPool(i < world_->brickPoolCount() ? i : 0).buffer, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet writes[BINDING_COUNT]{};
        for (uint32_t i = 0; i < BINDING_COUNT; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = f.set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        }
        writes[0].pImageInfo = &target;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[1].pBufferInfo = &ubo;
        for (int i = 0; i < 4; ++i) {
            writes[2 + i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[2 + i].pBufferInfo = &bufs[i];
        }
        writes[4].descriptorCount = GpuWorld::MAX_BRICK_POOLS;
        writes[4].pBufferInfo = pools.data();
        writes[6].descriptorCount = 2;
        writes[6].pImageInfo = pos;
        writes[7].pImageInfo = &albedo;
        writes[8].pImageInfo = &direct;
        writes[9].pImageInfo = &light;
        writes[10].descriptorCount = 2;
        writes[10].pImageInfo = hist;
        VkDescriptorBufferInfo exposure{exposureBuffer_.buffer, 0, VK_WHOLE_SIZE};
        writes[11].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[11].pBufferInfo = &exposure;
        const VkDescriptorImageInfo color = info(gColor_);
        const VkDescriptorImageInfo colorHist[2] = {info(colorHistory_[0]), info(colorHistory_[1])};
        writes[12].pImageInfo = &color;
        writes[13].descriptorCount = 2;
        writes[13].pImageInfo = colorHist;
        const VkDescriptorImageInfo indirect = info(gIndirect_);
        writes[14].pImageInfo = &indirect;
        VkDescriptorBufferInfo atmo{f.atmosphere.buffer, 0, sizeof(AtmosphereUniforms)};
        writes[15].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[15].pBufferInfo = &atmo;
        const VkDescriptorImageInfo transmittance = info(transmittanceLut_), skyView = info(skyViewLut_);
        const VkDescriptorImageInfo volume[2] = {info(volume_[0]), info(volume_[1])};
        writes[16].pImageInfo = &transmittance;
        writes[17].pImageInfo = &skyView;
        writes[18].descriptorCount = 2;
        writes[18].pImageInfo = volume;
        const VkDescriptorImageInfo sunShadow = info(sunShadowMap_);
        writes[19].pImageInfo = &sunShadow;
        VkDescriptorBufferInfo occupancy{world_->occupancyBuffer().buffer, 0, VK_WHOLE_SIZE};
        writes[20].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[20].pBufferInfo = &occupancy;
        const VkDescriptorImageInfo precip = info(precipMap_);
        writes[21].pImageInfo = &precip;
        VkDescriptorBufferInfo lightBuf{f.lights.buffer, 0, VK_WHOLE_SIZE};
        writes[22].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[22].pBufferInfo = &lightBuf;
        VkDescriptorBufferInfo modelBuf{modelBuffer_.buffer, 0, VK_WHOLE_SIZE};
        writes[23].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[23].pBufferInfo = &modelBuf;
        VkDescriptorBufferInfo instanceBuf{f.instances.buffer, 0, VK_WHOLE_SIZE};
        writes[24].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[24].pBufferInfo = &instanceBuf;
        VkDescriptorBufferInfo swayOcc{world_->swayOccupancyBuffer().buffer, 0, VK_WHOLE_SIZE};
        writes[25].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[25].pBufferInfo = &swayOcc;
        const VkDescriptorImageInfo interaction = info(interactionMap_);
        writes[26].pImageInfo = &interaction;
        const VkDescriptorImageInfo clouds[2] = {info(cloudMap_[0]), info(cloudMap_[1])};
        writes[27].descriptorCount = 2;
        writes[27].pImageInfo = clouds;
        const VkDescriptorImageInfo snowGround = info(snowGround_), snowSurface = info(snowSurface_), snowMax = info(snowMax_);
        writes[28].pImageInfo = &snowGround;
        writes[29].pImageInfo = &snowSurface;
        writes[30].pImageInfo = &snowMax;
        VkDescriptorBufferInfo seasonBuf{seasonBuffer_.buffer, 0, VK_WHOLE_SIZE};
        writes[31].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[31].pBufferInfo = &seasonBuf;
        const VkDescriptorImageInfo canopy = info(canopyMap_);
        writes[32].pImageInfo = &canopy;
        VkDescriptorBufferInfo treeBuf{f.trees.buffer, 0, VK_WHOLE_SIZE};
        writes[33].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[33].pBufferInfo = &treeBuf;
        VkDescriptorBufferInfo portalBuf{f.portal.buffer, 0, VK_WHOLE_SIZE};
        writes[34].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[34].pBufferInfo = &portalBuf;
        VkDescriptorBufferInfo farBuf{farBuffer_.buffer, 0, VK_WHOLE_SIZE};
        writes[35].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[35].pBufferInfo = &farBuf;
        const VkDescriptorImageInfo drifts = info(snowDriftMap_);
        writes[36].pImageInfo = &drifts;
        VkDescriptorBufferInfo plumeBuf{f.plumes.buffer, 0, VK_WHOLE_SIZE};
        writes[37].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[37].pBufferInfo = &plumeBuf;
        VkDescriptorBufferInfo surfBuf{f.surf.buffer, 0, VK_WHOLE_SIZE};
        writes[38].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[38].pBufferInfo = &surfBuf;
        VkDescriptorBufferInfo riverBuf{f.rivers.buffer, 0, VK_WHOLE_SIZE};
        writes[39].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[39].pBufferInfo = &riverBuf;
        const VkDescriptorImageInfo bloomInfo = info(bloomLevels_);
        writes[40].pImageInfo = &bloomInfo;
        const VkDescriptorBufferInfo glowBufs[2] = {{glowBuffer_.buffer, 0, VK_WHOLE_SIZE}, {f.glow.buffer, 0, VK_WHOLE_SIZE}};
        for (uint32_t i = 0; i < 2; ++i) {
            writes[41 + i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[41 + i].pBufferInfo = &glowBufs[i];
        }
        vkUpdateDescriptorSets(vk_->device, BINDING_COUNT, writes, 0, nullptr);
    }
}

void Renderer::initImGui() {
    ImGui_ImplVulkan_InitInfo info{};
    info.Instance = vk_->instance;
    info.PhysicalDevice = vk_->physicalDevice;
    info.Device = vk_->device;
    info.QueueFamily = vk_->queueFamily;
    info.Queue = vk_->queue;
    info.DescriptorPoolSize = 16;
    info.MinImageCount = 2;
    info.ImageCount = static_cast<uint32_t>(swapImages_.size());
    info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    info.UseDynamicRendering = true;
    info.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &swapFormat_;
    info.CheckVkResultFn = checkImGuiVk;
    ImGui_ImplVulkan_Init(&info);
}

void Renderer::setPortalView(std::shared_ptr<const FarView> view) {
    if (view == portalView_) return;
    portalView_ = std::move(view);
    ++portalVersion_;
}

void Renderer::setRenderScale(float scale) {
    scale = std::clamp(scale, 0.25f, 2.0f);
    if (std::abs(scale - settings_.renderScale) < 1e-3f) return;
    settings_.renderScale = scale;
    resizeRequested_ = true;
}

void Renderer::setVsync(bool vsync) {
    if (vsync == settings_.vsync) return;
    settings_.vsync = vsync;
    resizeRequested_ = true;
}

void Renderer::render(const std::function<FrameUniforms()>& makeUniforms) {
    if (resizeRequested_) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        if (w == 0 || h == 0) return; // minimized
        vkDeviceWaitIdle(vk_->device);
        destroySwapchain();
        createSwapchain();
        destroyTargets();
        createTarget();
        writeDescriptors();
        ImGui_ImplVulkan_SetMinImageCount(2);
        resizeRequested_ = false;
    }

    Frame& f = frames_[current_];
    {
        VOX_PROFILE_SCOPE("Render: Warten auf GPU");
        VK_CHECK(vkWaitForFences(vk_->device, 1, &f.fence, VK_TRUE, UINT64_MAX));
    }

    // GPU timing of the previous use of this frame slot: uploads, ray march, blit/copies, overlay.
    if (f.timestampsValid) {
        uint64_t ts[PASS_COUNT + 1];
        if (vkGetQueryPoolResults(vk_->device, f.timestamps, 0, PASS_COUNT + 1, sizeof(ts), ts, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            const auto ms = [&](int a, int b) { return static_cast<double>(ts[b] - ts[a]) * timestampPeriod_ * 1e-6; };
            gpuMs_ = gpuMs_ * 0.9 + 0.1 * ms(0, PASS_COUNT);
            for (int i = 0; i < PASS_COUNT; ++i) passMs_[i] = passMs_[i] * 0.9 + 0.1 * ms(i, i + 1);
            gpuLastMs_ = ms(0, PASS_COUNT);
            gpuPasses_.clear();
            for (int i = 0; i < PASS_COUNT; ++i) gpuPasses_.emplace_back(PASS_LABELS[i], static_cast<float>(ms(i, i + 1)));
            prof::gpuPasses(gpuPasses_); // profiler: raw times of this frame
            prof::gpuTimeline(ts, PASS_LABELS, PASS_COUNT); // Tracy GPU zones (no-op without VOX_TRACY)
        }
    }
    if (screenshotCopied_ && screenshotFrame_ == current_) {
        if (screenshotUi_) saveUiScreenshot();
        else saveScreenshot();
    }

    uint32_t imageIndex = 0;
    static const int S_ACQUIRE = prof::registerScope("Render: Acquire");
    static const int S_RECORD = prof::registerScope("Render: Aufzeichnen");
    static const int S_SUBMIT = prof::registerScope("Render: Submit + Present");
    std::optional<prof::Scope> phase(std::in_place, S_ACQUIRE);
    VkResult acquire = vkAcquireNextImageKHR(vk_->device, swapchain_, UINT64_MAX, f.imageAvailable, VK_NULL_HANDLE, &imageIndex);
    if (acquire == VK_ERROR_OUT_OF_DATE_KHR) {
        resizeRequested_ = true;
        return;
    }
    if (acquire != VK_SUCCESS && acquire != VK_SUBOPTIMAL_KHR) VK_CHECK(acquire);
    VK_CHECK(vkResetFences(vk_->device, 1, &f.fence));

    if (modelsDirty_) {
        // New voxel models after init: both frames' descriptor sets point at the model buffer.
        vkDeviceWaitIdle(vk_->device);
        uploadVoxelModels();
        writeDescriptors();
    }
    world_->stageUploads(current_);
    FrameUniforms u = makeUniforms();
    u.flags.z = target_.extent.width;
    u.flags.w = target_.extent.height;
    u.origin.w = static_cast<int>(frameCounter_);
    // Previous camera for reprojection, moved into the current render origin's frame.
    const ivec3 originDelta = ivec3(prev_.origin) - ivec3(u.origin);
    // Averaged light must not outlive the light it was taken in (D-R22): when the sun jumps (time set by hand) or races,
    // fewer old frames count, down to none. In a normal day it moves far too little per frame to matter.
    const vec3 sunDir = vec3(atmosphere_.sunDir);
    const float sunMove = glm::length(sunDir - prevSunDir_);
    prevSunDir_ = sunDir;
    const float lightFrames = std::clamp(SUN_HISTORY_ANGLE / std::max(sunMove, 1e-6f), 1.0f, 1024.0f);
    u.prevCamPos = vec4(vec3(prev_.camPos) + vec3(originDelta), historyValid_ ? lightFrames : 0.0f);
    u.prevForward = prev_.camForward;
    u.prevRight = prev_.camRight;
    u.prevUp = prev_.camUp;
    u.lighting.w = std::clamp(u.camUp.w - prev_.camUp.w, 0.0f, 0.25f);
    u.misc.x = static_cast<int>(world_->brickPoolShift());
    if (u.taa.z > 0.5f) {
        const u32 i = frameCounter_ % 16u + 1u;
        u.taa.x = halton(i, 2) - 0.5f;
        u.taa.y = halton(i, 3) - 0.5f;
    } else {
        u.taa.x = u.taa.y = 0.0f;
    }
    historyIndex_ ^= 1u;
    u.temporal = ivec4(originDelta, static_cast<int>(historyIndex_));
    selectLights(u, f);
    if (instanceProvider) instanceProvider(static_cast<double>(u.camUp.w), instances_);
    prepareInstances(u, f);
    u.sway = vec4(std::max(windSway, 0.0f), windSwayRange / std::max(u.camPos.w, 1e-4f), windSwayLean, windSwayFlutter);
    if (windSwayTime >= 0.0f) windSwayTime += windSwayStep;
    u.swayTime = vec4(windSwayTime >= 0.0f ? windSwayTime : u.camUp.w, 0.0f, 0.0f, 0.0f);
    u.swayTime.y = std::abs(u.swayTime.x - lastSwayTime_) < 1.0f ? lastSwayTime_ : u.swayTime.x; // of the last frame
    lastSwayTime_ = u.swayTime.x;
    // Thin blades (D-R17): their wave pattern travels with the gusts (or with a fixed time in recordings). It repeats
    // every GRASS_WAVE_PERIOD, so the shader works near the render origin with exact floats anywhere in the world.
    {
        const dvec2 drift = windSwayTime >= 0.0f ? dvec2(atmosphere_.windMean) * static_cast<double>(windSwayTime)
                                                 : dvec2(atmosphere_.windGusts);
        const dvec2 org = dvec2(u.origin.x, u.origin.z) * static_cast<double>(u.camPos.w);
        const dvec2 broad = glm::mod(drift - org, dvec2(GRASS_WAVE_PERIOD));
        // The small waves travel at half speed; the gust offset wraps after hours, one jump then is invisible.
        const dvec2 ripples = glm::mod(0.5 * drift - org, dvec2(GRASS_WAVE_PERIOD));
        vec2 step = vec2(drift - grassDrift_);
        if (glm::dot(step, step) > 25.0f || !historyValid_) step = vec2(0.0f);
        grassDrift_ = drift;
        u.grass = vec4(windSway > 0.0f ? std::max(grassBlades, 0.0f) / std::max(u.camPos.w, 1e-4f) : 0.0f,
                       std::clamp(grassLight, 0.0f, 1.0f), step);
        u.grassDrift = vec4(vec2(broad), vec2(ripples));
    }
    // Snow height field (D-R6) only while there is snow to draw; the passes are skipped otherwise.
    const bool snowActive = snowRelief > 0.0f && snowMaterial != 0 && atmosphere_.snow.x > 0.004f &&
                            (static_cast<u32>(u.flags.x) & FEATURE_WEATHER) != 0;
    // Trees in the wind (D-R18).
    u.trees = u.treeFlutter = vec4(0.0f);
    if (treeWind && treeWind->active()) {
        auto* map = static_cast<vec4*>(f.trees.mapped);
        // Snow lies on the crowns as a height field that does not sway (D-R6): laden trees hardly move.
        const float load = snowActive ? 0.12f : 1.0f;
        const float top = treeWind->write({map, TreeWind::MAP_VALUES}, static_cast<int>(&f - frames_.data()), u.origin.y, load);
        const i64vec2 corner = treeWind->mapMin() - i64vec2(u.origin.x, u.origin.z);
        const float vs = std::max(u.camPos.w, 1e-4f);
        u.trees = vec4(static_cast<float>(corner.x), static_cast<float>(corner.y), TreeWind::MAP_TEXEL / vs, top);
        const dvec2 org = glm::mod(dvec2(u.origin.x, u.origin.z) * static_cast<double>(vs), dvec2(GRASS_WAVE_PERIOD));
        u.treeFlutter = vec4(vec2(org), load * treeWind->strength * treeWind->flutter * std::min(0.007f * windSpeed, 0.07f) / vs, 0.0f);
    }
    u.snowDrifts = snowDrift;
    u.snowRelief = vec4(static_cast<float>(snowMaterial), snowActive ? 1.0f : 0.0f, std::max(snowReliefFade, 1.0f),
                        std::max(snowShadowRange, 0.0f) / std::max(u.camPos.w, 1e-4f));
    // Colors over the year (D-R11): keys per material, phase from the calendar (or fixed).
    if (seasonsDirty_ && seasonBuffer_.mapped) {
        const size_t n = std::min<size_t>(seasons_.size(), MAX_SEASON_MATERIALS);
        if (n > 0) std::memcpy(seasonBuffer_.mapped, seasons_.data(), n * sizeof(GpuSeason));
        seasonCount_ = static_cast<u32>(n);
        seasonsDirty_ = false;
        foliageWindows_.clear();
        for (size_t i = 0; i < n; ++i)
            if (seasons_[i].foliage.x >= 0.0f &&
                std::find(foliageWindows_.begin(), foliageWindows_.end(), seasons_[i].foliage) == foliageWindows_.end())
                foliageWindows_.push_back(seasons_[i].foliage);
    }
    const float yearP = yearPhase - std::floor(yearPhase);
    // Leaf fall (D-R12): the per-voxel test only runs while some deciduous leaves are thinned out.
    // With the phenology per place (D-R13) the phase differs by altitude, so the test stays on.
    bool thinned = leafFall && phenologyPhase && !foliageWindows_.empty();
    if (leafFall)
        for (const vec4& w : foliageWindows_) thinned = thinned || foliageAmount(w, yearP) < 1.0f;
    u.season = vec4(yearP, static_cast<float>(seasonCount_), thinned ? 1.0f : 0.0f, phenologyPhase ? 1.0f : 0.0f);
    // Leaf litter (D-R15): only with the phenology per place, which knows how much lies.
    const bool litterActive = leafLitter > 0.0f && phenologyPhase && !foliageWindows_.empty();
    u.litter = vec4(litterActive ? leafLitter : 0.0f, CANOPY_TEXEL, std::max(leafLitterSize, 0.005f),
                    std::max(leafLitterDepth, 1e-3f));
    // Water in motion (D-R10): the nearest waterfalls relative to the render origin.
    {
        const int n = std::min<int>(static_cast<int>(waterfalls_.size()), MAX_FALLS);
        for (int i = 0; i < n; ++i) {
            const Waterfall& w = waterfalls_[i];
            const vec3 rel = vec3(w.lip - dvec3(ivec3(u.origin)));
            u.falls[i] = vec4(rel, w.drop);
            u.fallDirs[i] = vec4(w.dir, w.width, 0.0f);
        }
        u.waterFx = vec4(fallSpeed, foamRate, mistDensity, static_cast<float>(n));
    }
    // Land behind the active portal (D-R24): copied once per frame slot when it changes.
    if (portalView_ && f.portalVersion != portalVersion_) {
        std::memcpy(f.portal.mapped, portalView_->cells.data(), portalView_->cells.size() * sizeof(u32));
        f.portalVersion = portalVersion_;
    }
    // Sand on the crests of dunes (D-G52): the map when it changed, its place relative to the camera always.
    {
        vec4 head[3] = {};
        if (const auto map = sandPlumes ? sandPlumes->map() : nullptr; map && sandPlumes->amount() > 0.0f && !sandPlumesHidden) {
            if (f.plumesShown != map) {
                std::memcpy(static_cast<char*>(f.plumes.mapped) + sizeof(head), map->words.data(), map->words.size() * sizeof(u32));
                f.plumesShown = map;
            }
            const double vs = u.camPos.w;
            const dvec3 eye = dvec3(u.origin.x + static_cast<double>(u.camPos.x), u.origin.y + static_cast<double>(u.camPos.y), u.origin.z + static_cast<double>(u.camPos.z)) * vs;
            const dvec2 at = map->corner - dvec2(eye.x, eye.z);
            head[0] = vec4(vec2(at), static_cast<float>(map->base - eye.y), sandPlumes->amount());
            head[1] = vec4(vec2(map->corner - glm::floor(map->corner / 4096.0) * 4096.0), map->dir);
            head[2] = vec4(sandPlumes->params.density, sandPlumes->params.range, head[0].z + map->lowest - 6.0f, head[0].z + map->highest + 6.0f);
        }
        std::memcpy(f.plumes.mapped, head, sizeof(head));
    }
    // Current of the rivers (D-W52), likewise; its place relative to the render origin.
    {
        vec4 head(0.0f);
        if (const auto map = riverFlow ? riverFlow->map() : nullptr; map && map->strongest > 0.0f && riverFlow->params.look > 0.0f) {
            if (f.riversShown != map) {
                std::memcpy(static_cast<char*>(f.rivers.mapped) + sizeof(head), map->cells.data(), map->cells.size() * sizeof(u32));
                f.riversShown = map;
            }
            head = vec4(vec2(map->corner - dvec2(u.origin.x, u.origin.z) * static_cast<double>(u.camPos.w)), 1.0f / RiverFlow::CELL, riverFlow->params.look);
        }
        std::memcpy(f.rivers.mapped, &head, sizeof(head));
    }
    // Light in the air of caves (D-H39): what glows around the camera, poured into cells when it or the window changed.
    if (caveAir.w > 0.0f && caveGlow > 0.0f) {
        const i64vec3 lo = CaveGlow::window(dvec3(ivec3(u.origin)) + dvec3(u.camPos));
        if (f.glowVersion != world_->lightsVersion() || f.glowMin != lo) {
            CaveGlow::pour(world_->lights(), world_->materialTable(), lo, static_cast<u32*>(f.glow.mapped));
            f.glowVersion = world_->lightsVersion();
            f.glowMin = lo;
        }
        u.glowMin = ivec4(ivec3(lo), 0);
        u.glowPrev = historyValid_ && prev_.glowInfo.x > 0.0f ? ivec4(ivec3(prev_.glowMin), 1) : ivec4(0);
        u.glowInfo = vec4(CaveGlow::CELL, 0.45f, 0.015f, caveGlow);
        u.caveAir = caveAir;
        u.caveAirLook = vec4(vec3(caveAirLook), std::max(caveGlowLimit, 1e-3f));
    }
    // Surf (D-R33): likewise.
    {
        vec4 head[3] = {};
        if (const auto map = surf ? surf->map() : nullptr; map && surf->params.strength > 0.0f) {
            if (f.surfShown != map) {
                std::memcpy(static_cast<char*>(f.surf.mapped) + sizeof(head), map->words.data(), map->words.size() * sizeof(u32));
                f.surfShown = map;
            }
            const double period = surf->params.period, vs = u.camPos.w;
            const double phase = (map->start - static_cast<double>(u.swayTime.x)) / period;
            head[0] = vec4(vec2(map->corner - dvec2(u.origin.x, u.origin.z) * vs), static_cast<float>(phase - 1024.0 * std::floor(phase / 1024.0)), surf->params.strength);
            head[1] = vec4(static_cast<float>(period), 1.25f * map->highest * surf->params.strength, static_cast<float>(surfWater), 0.0f);
            head[2] = vec4(surf->params.splash, surf->params.splash * 1.35f * map->burst * surf->params.strength, 0.0f, 0.0f);
        }
        std::memcpy(f.surf.mapped, head, sizeof(head));
    }
    // Land beyond the voxels (D-R27): at most one new ring per frame; the uniforms describe what this frame finds there.
    int farUpload = -1;
    u.farInfo = vec4(0.0f, 0.0f, waterMirror, 0.0f);
    for (int i = 0; i < FarField::RINGS; ++i) {
        if (farShown_[i] != farWanted_[i] && (!farWanted_[i] || farUpload < 0)) {
            if (farWanted_[i]) {
                std::memcpy(f.farStaging.mapped, farWanted_[i]->words.data(), farWanted_[i]->words.size() * sizeof(u32));
                vmaFlushAllocation(vk_->allocator, f.farStaging.allocation, 0, VK_WHOLE_SIZE);
                farUpload = i;
            }
            farShown_[i] = farWanted_[i];
        }
        u.farRings[i] = vec4(0.0f);
        if (const auto& r = farShown_[i]) {
            const dvec2 corner = dvec2(r->corner - i64vec2(u.origin.x, u.origin.z)) * static_cast<double>(u.camPos.w);
            u.farRings[i] = vec4(vec2(corner), r->spacing, 1.0f);
            u.farInfo.x = 1.0f;
            u.farInfo.w = farShadows ? 1.0f : 0.0f;
            u.farInfo.y = std::max(u.farInfo.y, r->highest);
        }
    }
    std::memcpy(f.uniforms.mapped, &u, sizeof(u));
    std::memcpy(f.atmosphere.mapped, &atmosphere_, sizeof(atmosphere_));
    prev_ = u;
    historyValid_ = true;

    phase.emplace(S_RECORD);
    VkCommandBuffer cmd = f.cmd;
    VK_CHECK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd, &bi));
    vkCmdResetQueryPool(cmd, f.timestamps, 0, PASS_COUNT + 1);

    world_->recordUploads(cmd, current_);
    recordReservedModels(cmd); // D-W59
    for (const auto& [id, hook] : uploadHooks_) hook(cmd, current_);

    if (farUpload >= 0) {
        VkMemoryBarrier2 read{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2}; // the last frame may still read the ring
        read.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        read.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        read.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.memoryBarrierCount = 1;
        dep.pMemoryBarriers = &read;
        vkCmdPipelineBarrier2(cmd, &dep);
        constexpr VkDeviceSize bytes = sizeof(u32) * FarRing::WORDS;
        const VkBufferCopy region{0, bytes * static_cast<VkDeviceSize>(farUpload), bytes};
        vkCmdCopyBuffer(cmd, f.farStaging.buffer, farBuffer_.buffer, 1, &region);
    }

    // Ray march -> temporal accumulation -> composite. The first barrier also orders this frame's writes after
    // the previous frame's reads of the same images (they share one queue).
    const uint32_t gx = (target_.extent.width + 7) / 8, gy = (target_.extent.height + 7) / 8;
    computeBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
    imageBarrier(cmd, target_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                 VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, f.timestamps, 0);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &f.set, 0, nullptr);
    // Passes, each followed by a timestamp (GPU time per pass in the debug UI and logs).
    const VkPipeline passes[PASS_COUNT] = {skyViewPipeline_,   cloudsPipeline_,   raymarchPipeline_, farPipeline_, indirectPipeline_,  temporalPipeline_,
                                           volumetricPipeline_, exposurePipeline_, compositePipeline_, taaPipeline_, bloomPipeline_};
    const uint32_t hx = ((target_.extent.width + 1) / 2 + 7) / 8, hy = ((target_.extent.height + 1) / 2 + 7) / 8;
    for (int i = 0; i < PASS_COUNT; ++i) {
        if (i > 0) computeBarrier(cmd);
        if (passes[i] == skyViewPipeline_) {
            // Refresh a quarter of the precipitation map (read by the ray march); same timing slot as the sky.
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, precipMapPipeline_);
            vkCmdDispatch(cmd, (PRECIP_MAP_SIZE.width + 7) / 8, (PRECIP_MAP_SIZE.height / 4 + 7) / 8, 1);
            // A sixteenth of the canopy map for the leaf litter (D-R15), read by the ray march.
            if (litterActive) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, canopyMapPipeline_);
                vkCmdDispatch(cmd, (CANOPY_MAP_SIZE.width + 7) / 8, (CANOPY_MAP_SIZE.height / 16 + 7) / 8, 1);
            }
            // Plants pushed aside by bodies (D-W8), read by the ray march.
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, interactionPipeline_);
            vkCmdDispatch(cmd, (INTERACTION_SIZE.width + 7) / 8, (INTERACTION_SIZE.height + 7) / 8, 1);
            // The sky view LUT reads the transmittance LUT: two dispatches, one timing slot.
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, skyTransmittancePipeline_);
            vkCmdDispatch(cmd, (TRANSMITTANCE_LUT_SIZE.width + 7) / 8, (TRANSMITTANCE_LUT_SIZE.height + 7) / 8, 1);
            // Snow height field (D-R6): ground under the snow (new and due columns) and this frame's surface from
            // the weather's depth and tracks (reads precipitation and interaction maps), then the coarse maxima.
            computeBarrier(cmd);
            if (snowActive) {
                if (snowDrift.z > 0.5f) { // where the wind left it (D-W48), from the heights of the precipitation map
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, snowDriftPipeline_);
                    vkCmdDispatch(cmd, (PRECIP_MAP_SIZE.width + 7) / 8, (PRECIP_MAP_SIZE.height / 8 + 7) / 8, 1);
                    computeBarrier(cmd);
                }
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, snowSurfacePipeline_);
                vkCmdDispatch(cmd, SNOW_MAP_SIZE.width / 8, SNOW_MAP_SIZE.height / 8, 1);
                computeBarrier(cmd);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, snowMaxPipeline_);
                vkCmdDispatch(cmd, 1, 1, 1);
            }
        } else if (passes[i] == cloudsPipeline_) {
            // Carry last frame's cloud map over, moved with the drift; same timing slot (D-W12).
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, cloudsAdvectPipeline_);
            vkCmdDispatch(cmd, (CLOUD_MAP_SIZE.width + 7) / 8, (CLOUD_MAP_SIZE.height + 7) / 8, 1);
            computeBarrier(cmd);
        } else if (passes[i] == volumetricPipeline_) {
            // Refresh a quarter of the sun shadow map (read by the volumetric samples); same timing slot.
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, sunShadowPipeline_);
            vkCmdDispatch(cmd, (SUN_SHADOW_SIZE.width + 7) / 8, (SUN_SHADOW_SIZE.height / 4 + 7) / 8, 1);
            if (u.glowInfo.x > 0.0f) { // light in the air of caves (D-H39)
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, glowPipeline_);
                for (int k = 0; k < std::max(caveGlowSteps, 1); ++k) {
                    if (k > 0) computeBarrier(cmd);
                    vkCmdDispatch(cmd, (CaveGlow::X + 7) / 8, (CaveGlow::Y + 7) / 8, (CaveGlow::Z + 7) / 8);
                }
            }
            computeBarrier(cmd);
        }
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, passes[i]);
        if (passes[i] == bloomPipeline_) { // D-R37; steps as in bloom.comp
            constexpr int UP = 16, MERGE = 32;
            // The widest level is about 8 to 16 texels high, so the glow covers the same part of the picture at any resolution.
            int levels = 1;
            while (levels < 9 && (target_.extent.height >> (levels + 1)) >= 8) ++levels;
            auto step = [&](int phase, int level) {
                const int32_t push[2] = {phase, levels};
                const uint32_t w = ((target_.extent.width - 1) >> (level + 1)) + 1, h = ((target_.extent.height - 1) >> (level + 1)) + 1;
                vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push);
                vkCmdDispatch(cmd, (w + 7) / 8, (h + 7) / 8, 1);
                computeBarrier(cmd);
            };
            if (bloom > 0.0f) {
                for (int k = 0; k < levels; ++k) step(k, k);
                for (int k = levels - 2; k >= 0; --k) step(UP + k, k);
                step(MERGE, -1);
            }
        } else if (passes[i] == exposurePipeline_) vkCmdDispatch(cmd, 1, 1, 1);
        else if (passes[i] == indirectPipeline_ || passes[i] == volumetricPipeline_) vkCmdDispatch(cmd, hx, hy, 1);
        else if (passes[i] == skyViewPipeline_)
            vkCmdDispatch(cmd, (SKY_VIEW_LUT_SIZE.width + 7) / 8, (SKY_VIEW_LUT_SIZE.height + 7) / 8, 1);
        else if (passes[i] == cloudsPipeline_) // a sixteenth of the cloud map: one texel of each 4 x 4 block (D-W12)
            vkCmdDispatch(cmd, (CLOUD_MAP_SIZE.width / 4 + 7) / 8, (CLOUD_MAP_SIZE.height / 4 + 7) / 8, 1);
        else vkCmdDispatch(cmd, gx, gy, 1);
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, f.timestamps, static_cast<uint32_t>(i + 1));
    }

    // Blit to the swapchain (scales and converts to sRGB).
    imageBarrier(cmd, target_.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
                 VK_ACCESS_2_TRANSFER_READ_BIT);
    VkImage swapImage = swapImages_[imageIndex];
    imageBarrier(cmd, swapImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_BLIT_BIT,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {static_cast<int32_t>(target_.extent.width), static_cast<int32_t>(target_.extent.height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {static_cast<int32_t>(swapExtent_.width), static_cast<int32_t>(swapExtent_.height), 1};
    vkCmdBlitImage(cmd, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, swapImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_LINEAR);

    if (!screenshotPath_.empty() && !screenshotCopied_ && !screenshotUi_) {
        const VkDeviceSize bytes = static_cast<VkDeviceSize>(target_.extent.width) * target_.extent.height * 8;
        if (screenshotBuffer_.size < bytes) {
            vk_->destroyBuffer(screenshotBuffer_);
            screenshotBuffer_ = vk_->createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, "screenshot");
        }
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {target_.extent.width, target_.extent.height, 1};
        vkCmdCopyImageToBuffer(cmd, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, screenshotBuffer_.buffer, 1, &region);
        screenshotCopied_ = true;
        screenshotFrame_ = current_;
    }

    // ImGui overlay.
    imageBarrier(cmd, swapImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = swapViews_[imageIndex];
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, swapExtent_};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &color;
    vkCmdBeginRendering(cmd, &ri);
    if (ImDrawData* dd = ImGui::GetDrawData()) ImGui_ImplVulkan_RenderDrawData(dd, cmd);
    vkCmdEndRendering(cmd);
    if (!screenshotPath_.empty() && !screenshotCopied_ && screenshotUi_) {
        // Copy the final image (scene + overlay) for a UI screenshot.
        const VkDeviceSize bytes = static_cast<VkDeviceSize>(swapExtent_.width) * swapExtent_.height * 4;
        if (screenshotBuffer_.size < bytes) {
            vk_->destroyBuffer(screenshotBuffer_);
            screenshotBuffer_ = vk_->createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, "screenshot");
        }
        imageBarrier(cmd, swapImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {swapExtent_.width, swapExtent_.height, 1};
        vkCmdCopyImageToBuffer(cmd, swapImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, screenshotBuffer_.buffer, 1, &region);
        imageBarrier(cmd, swapImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
        screenshotCopied_ = true;
        screenshotFrame_ = current_;
    } else {
        imageBarrier(cmd, swapImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_NONE, 0);
    }
    VK_CHECK(vkEndCommandBuffer(cmd));

    phase.emplace(S_SUBMIT);
    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    wait.semaphore = f.imageAvailable;
    wait.stageMask = VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    signal.semaphore = renderFinished_[imageIndex];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkCommandBufferSubmitInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cbi.commandBuffer = cmd;
    VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    si.waitSemaphoreInfoCount = 1;
    si.pWaitSemaphoreInfos = &wait;
    si.commandBufferInfoCount = 1;
    si.pCommandBufferInfos = &cbi;
    si.signalSemaphoreInfoCount = 1;
    si.pSignalSemaphoreInfos = &signal;
    VK_CHECK(vkQueueSubmit2(vk_->queue, 1, &si, f.fence));
    f.timestampsValid = true;

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &renderFinished_[imageIndex];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &imageIndex;
    const VkResult present = vkQueuePresentKHR(vk_->queue, &pi);
    if (present == VK_ERROR_OUT_OF_DATE_KHR || present == VK_SUBOPTIMAL_KHR) resizeRequested_ = true;
    else if (present != VK_SUCCESS) VK_CHECK(present);

    current_ = (current_ + 1) % FRAMES;
    frameCounter_++;
}

std::string Renderer::passTimings() const {
    std::string s;
    for (int i = 0; i < PASS_COUNT; ++i) s += std::format("{}{} {:.2f}", i ? ", " : "", PASS_NAMES[i], passMs_[i]);
    return s + std::format(" | total {:.2f} ms", gpuMs_);
}

float Renderer::exposure() const {
    vmaInvalidateAllocation(vk_->allocator, exposureBuffer_.allocation, 0, VK_WHOLE_SIZE);
    return static_cast<const volatile float*>(exposureBuffer_.mapped)[0];
}
float Renderer::averageLuminance() const {
    vmaInvalidateAllocation(vk_->allocator, exposureBuffer_.allocation, 0, VK_WHOLE_SIZE);
    return static_cast<const volatile float*>(exposureBuffer_.mapped)[1];
}

float Renderer::litShare() const {
    vmaInvalidateAllocation(vk_->allocator, exposureBuffer_.allocation, 0, VK_WHOLE_SIZE);
    return static_cast<const volatile float*>(exposureBuffer_.mapped)[2];
}

void Renderer::saveScreenshot() {
    const u32 w = target_.extent.width, h = target_.extent.height;
    const u16* src = static_cast<const u16*>(screenshotBuffer_.mapped);
    vmaInvalidateAllocation(vk_->allocator, screenshotBuffer_.allocation, 0, VK_WHOLE_SIZE);
    SDL_Surface* surface = SDL_CreateSurface(static_cast<int>(w), static_cast<int>(h), SDL_PIXELFORMAT_RGB24);
    auto toSrgb = [](float c) {
        c = std::clamp(c, 0.0f, 1.0f);
        c = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
        return static_cast<u8>(std::lround(c * 255.0f));
    };
    for (u32 y = 0; y < h; ++y) {
        u8* row = static_cast<u8*>(surface->pixels) + y * surface->pitch;
        for (u32 x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) row[x * 3 + c] = toSrgb(glm::unpackHalf1x16(src[(y * w + x) * 4 + c]));
    }
    if (!SDL_SaveBMP(surface, screenshotPath_.string().c_str())) log::error("Saving screenshot failed: {}", SDL_GetError());
    else log::info("Screenshot saved: {} (exposure {:.2f}, scene luminance {:.3f})", screenshotPath_.string(), exposure(),
                   averageLuminance());
    SDL_DestroySurface(surface);
    screenshotPath_.clear();
    screenshotCopied_ = false;
    screenshotFrame_ = -1;
}

void Renderer::saveUiScreenshot() {
    const u32 w = swapExtent_.width, h = swapExtent_.height;
    vmaInvalidateAllocation(vk_->allocator, screenshotBuffer_.allocation, 0, VK_WHOLE_SIZE);
    const u8* src = static_cast<const u8*>(screenshotBuffer_.mapped);
    const bool bgra = swapFormat_ == VK_FORMAT_B8G8R8A8_SRGB || swapFormat_ == VK_FORMAT_B8G8R8A8_UNORM;
    SDL_Surface* surface = SDL_CreateSurface(static_cast<int>(w), static_cast<int>(h), SDL_PIXELFORMAT_RGB24);
    for (u32 y = 0; y < h; ++y) {
        u8* row = static_cast<u8*>(surface->pixels) + y * surface->pitch;
        for (u32 x = 0; x < w; ++x) {
            const u8* p = src + (static_cast<size_t>(y) * w + x) * 4;
            row[x * 3 + 0] = bgra ? p[2] : p[0];
            row[x * 3 + 1] = p[1];
            row[x * 3 + 2] = bgra ? p[0] : p[2];
        }
    }
    if (!SDL_SaveBMP(surface, screenshotPath_.string().c_str())) log::error("Saving screenshot failed: {}", SDL_GetError());
    else log::info("Screenshot saved (with UI): {}", screenshotPath_.string());
    SDL_DestroySurface(surface);
    screenshotPath_.clear();
    screenshotCopied_ = false;
    screenshotUi_ = false;
    screenshotFrame_ = -1;
}

} // namespace vox
