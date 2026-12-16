#pragma once
// Frame loop: uploads world changes, ray marches the world in a compute shader into an
// HDR storage image (optionally at reduced resolution), blits it to the swapchain and
// draws the Dear ImGui overlay on top.
#include "render/GpuWorld.hpp"
#include "render/VulkanContext.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

struct SDL_Window;

namespace vox {

// Must match `Frame` in shaders/common.glsl (std140).
struct LevelUniform {
    ivec4 gridMinRel; // xyz: min chunk relative to the render origin (this level's chunks), w: committed
    ivec4 slotOffset; // xyz: render-origin chunk coord mod grid
};
struct FrameUniforms {
    vec4 camPos;     // xyz: camera relative to render origin (level-0 voxels), w: voxel size (m)
    vec4 camForward; // w: tan(fovY / 2)
    vec4 camRight;   // w: aspect ratio
    vec4 camUp;      // w: time (s)
    vec4 sunDir;     // xyz: direction towards the sun, w: sun intensity
    vec4 sunColor;   // rgb, w: ambient strength
    vec4 skyZenith;  // rgb, w: fog density (1/m)
    vec4 skyHorizon; // rgb, w: exposure
    ivec4 grid;      // xyz: chunks per level, w: level count
    ivec4 origin;    // xyz: render origin (low 32 bits, level-0 voxels), w: frame index
    uvec4 flags;     // x: feature bits, y: debug view, z/w: render size
    vec4 cursor;     // xyz: brush center (relative, level-0 voxels), w: brush radius (0 = off)
    vec4 lantern;    // rgb: color * intensity, w: range (voxels)
    LevelUniform levels[MAX_LEVELS];
};

enum RenderFeatures : u32 {
    FEATURE_SHADOWS = 1u << 0,
    FEATURE_AO = 1u << 1,
    FEATURE_SKY_OCCLUSION = 1u << 2,
    FEATURE_LANTERN = 1u << 3,
    FEATURE_WATER = 1u << 4,
};

struct RenderSettings {
    float renderScale = 1.0f;
    bool vsync = true;
    bool validation = false;
};

class Renderer {
public:
    void init(VulkanContext& vk, SDL_Window* window, GpuWorld& world, const RenderSettings& settings);
    void shutdown();

    // Renders and presents one frame. ImGui::Render() must have been called before.
    void render(const FrameUniforms& uniforms);
    void requestResize() { resizeRequested_ = true; }
    void setRenderScale(float scale);
    float renderScale() const { return settings_.renderScale; }
    void setVsync(bool vsync);
    VkExtent2D renderExtent() const { return target_.extent; }
    VkExtent2D swapchainExtent() const { return swapExtent_; }
    u32 frameIndex() const { return frameCounter_; }
    // Saves the next rendered frame as BMP (used for automated screenshots).
    void requestScreenshot(const std::filesystem::path& path) { screenshotPath_ = path; }
    bool screenshotPending() const { return !screenshotPath_.empty(); }
    double gpuFrameMs() const { return gpuMs_; }

private:
    void createSwapchain();
    void destroySwapchain();
    void createTarget();
    void createPipeline();
    void initImGui();
    void writeDescriptors();
    void saveScreenshot();

    static constexpr int FRAMES = GpuWorld::FRAMES;
    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        Buffer uniforms;
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkQueryPool timestamps = VK_NULL_HANDLE;
        bool timestampsValid = false;
    };

    VulkanContext* vk_ = nullptr;
    SDL_Window* window_ = nullptr;
    GpuWorld* world_ = nullptr;
    RenderSettings settings_;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapFormat_ = VK_FORMAT_UNDEFINED;
    VkExtent2D swapExtent_{};
    std::vector<VkImage> swapImages_;
    std::vector<VkImageView> swapViews_;
    std::vector<VkSemaphore> renderFinished_;
    bool resizeRequested_ = false;

    Image target_;
    Buffer screenshotBuffer_;
    std::filesystem::path screenshotPath_;
    bool screenshotCopied_ = false;
    int screenshotFrame_ = -1;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;

    std::array<Frame, FRAMES> frames_;
    int current_ = 0;
    u32 frameCounter_ = 0;
    double gpuMs_ = 0.0;
    float timestampPeriod_ = 1.0f;
};

} // namespace vox
