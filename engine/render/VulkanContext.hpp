#pragma once
// Vulkan 1.3 instance/device setup, memory allocation (VMA) and small helpers.
#include "core/Types.hpp"

#include <volk.h>
#include <vk_mem_alloc.h>

#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>

struct SDL_Window;

namespace vox {

void vkCheck(VkResult result, const char* what);
#define VK_CHECK(expr) ::vox::vkCheck((expr), #expr)

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceSize size = 0;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkExtent2D extent{};
    VkFormat format = VK_FORMAT_UNDEFINED;
};

class VulkanContext {
public:
    void init(SDL_Window* window, bool validation);
    void shutdown();

    Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible, const char* name = nullptr);
    void destroyBuffer(Buffer& b);
    Image createImage2D(VkExtent2D extent, VkFormat format, VkImageUsageFlags usage, const char* name = nullptr);
    void destroyImage(Image& img);
    VkShaderModule loadShader(const std::filesystem::path& spv);
    void immediateSubmit(const std::function<void(VkCommandBuffer)>& record);
    void setName(VkObjectType type, uint64_t handle, const char* name);

    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    VkDevice device = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    VkQueue queue = VK_NULL_HANDLE;
    VmaAllocator allocator = VK_NULL_HANDLE;
    bool debugUtils = false;

private:
    VkCommandPool uploadPool_ = VK_NULL_HANDLE;
    VkFence uploadFence_ = VK_NULL_HANDLE;
};

} // namespace vox
