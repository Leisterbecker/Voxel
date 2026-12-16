#include "render/Renderer.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <glm/gtc/packing.hpp>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstring>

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
        VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qci.queryCount = 2;
        VK_CHECK(vkCreateQueryPool(vk.device, &qci, nullptr, &f.timestamps));
    }

    createSwapchain();
    createTarget();
    createPipeline();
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
        vkDestroySemaphore(vk_->device, f.imageAvailable, nullptr);
        vkDestroyFence(vk_->device, f.fence, nullptr);
        vkDestroyCommandPool(vk_->device, f.pool, nullptr);
    }
    vkDestroyPipeline(vk_->device, pipeline_, nullptr);
    vkDestroyPipelineLayout(vk_->device, pipelineLayout_, nullptr);
    vkDestroyDescriptorPool(vk_->device, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(vk_->device, setLayout_, nullptr);
    vk_->destroyImage(target_);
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
    vk_->immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, target_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                     VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    });
}

void Renderer::createPipeline() {
    VkDescriptorSetLayoutBinding bindings[6]{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    for (uint32_t i = 2; i < 6; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    lci.bindingCount = 6;
    lci.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(vk_->device, &lci, nullptr, &setLayout_));

    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, FRAMES},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, FRAMES},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 * FRAMES}};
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
    VK_CHECK(vkCreatePipelineLayout(vk_->device, &plci, nullptr, &pipelineLayout_));

    VkShaderModule module = vk_->loadShader(paths::shaderDir() / "raymarch.comp.spv");
    VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = module;
    cpci.stage.pName = "main";
    cpci.layout = pipelineLayout_;
    VK_CHECK(vkCreateComputePipelines(vk_->device, VK_NULL_HANDLE, 1, &cpci, nullptr, &pipeline_));
    vkDestroyShaderModule(vk_->device, module, nullptr);
}

void Renderer::writeDescriptors() {
    for (Frame& f : frames_) {
        VkDescriptorImageInfo img{VK_NULL_HANDLE, target_.view, VK_IMAGE_LAYOUT_GENERAL};
        VkDescriptorBufferInfo ubo{f.uniforms.buffer, 0, sizeof(FrameUniforms)};
        VkDescriptorBufferInfo bufs[4] = {{world_->gridBuffer().buffer, 0, VK_WHOLE_SIZE},
                                          {world_->recordBuffer().buffer, 0, VK_WHOLE_SIZE},
                                          {world_->brickBuffer().buffer, 0, VK_WHOLE_SIZE},
                                          {world_->materialBuffer().buffer, 0, VK_WHOLE_SIZE}};
        VkWriteDescriptorSet writes[6]{};
        for (int i = 0; i < 6; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = f.set;
            writes[i].dstBinding = static_cast<uint32_t>(i);
            writes[i].descriptorCount = 1;
        }
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[0].pImageInfo = &img;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[1].pBufferInfo = &ubo;
        for (int i = 0; i < 4; ++i) {
            writes[2 + i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[2 + i].pBufferInfo = &bufs[i];
        }
        vkUpdateDescriptorSets(vk_->device, 6, writes, 0, nullptr);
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

void Renderer::render(const FrameUniforms& uniforms) {
    if (resizeRequested_) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        if (w == 0 || h == 0) return; // minimized
        vkDeviceWaitIdle(vk_->device);
        destroySwapchain();
        createSwapchain();
        vk_->destroyImage(target_);
        createTarget();
        writeDescriptors();
        ImGui_ImplVulkan_SetMinImageCount(2);
        resizeRequested_ = false;
    }

    Frame& f = frames_[current_];
    VK_CHECK(vkWaitForFences(vk_->device, 1, &f.fence, VK_TRUE, UINT64_MAX));

    // GPU timing of the previous use of this frame slot.
    if (f.timestampsValid) {
        uint64_t ts[2];
        if (vkGetQueryPoolResults(vk_->device, f.timestamps, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
            gpuMs_ = gpuMs_ * 0.9 + 0.1 * (static_cast<double>(ts[1] - ts[0]) * timestampPeriod_ * 1e-6);
    }
    if (screenshotCopied_ && screenshotFrame_ == current_) saveScreenshot();

    uint32_t imageIndex = 0;
    VkResult acquire = vkAcquireNextImageKHR(vk_->device, swapchain_, UINT64_MAX, f.imageAvailable, VK_NULL_HANDLE, &imageIndex);
    if (acquire == VK_ERROR_OUT_OF_DATE_KHR) {
        resizeRequested_ = true;
        return;
    }
    if (acquire != VK_SUCCESS && acquire != VK_SUBOPTIMAL_KHR) VK_CHECK(acquire);
    VK_CHECK(vkResetFences(vk_->device, 1, &f.fence));

    FrameUniforms u = uniforms;
    u.flags.z = target_.extent.width;
    u.flags.w = target_.extent.height;
    u.origin.w = static_cast<int>(frameCounter_);
    std::memcpy(f.uniforms.mapped, &u, sizeof(u));

    VkCommandBuffer cmd = f.cmd;
    VK_CHECK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd, &bi));
    vkCmdResetQueryPool(cmd, f.timestamps, 0, 2);

    world_->recordUploads(cmd, current_);

    // Ray march.
    imageBarrier(cmd, target_.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                 VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, f.timestamps, 0);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &f.set, 0, nullptr);
    vkCmdDispatch(cmd, (target_.extent.width + 7) / 8, (target_.extent.height + 7) / 8, 1);
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, f.timestamps, 1);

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

    if (!screenshotPath_.empty() && !screenshotCopied_) {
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
    imageBarrier(cmd, swapImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_NONE, 0);
    VK_CHECK(vkEndCommandBuffer(cmd));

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
    else log::info("Screenshot saved: {}", screenshotPath_.string());
    SDL_DestroySurface(surface);
    screenshotPath_.clear();
    screenshotCopied_ = false;
    screenshotFrame_ = -1;
}

} // namespace vox
