#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

struct VmaAllocator_T;
using VmaAllocator = VmaAllocator_T*;
struct VmaAllocation_T;
using VmaAllocation = VmaAllocation_T*;

namespace vx::gpu {

struct Buffer {
    VkBuffer      handle    = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkDeviceSize  size      = 0;
    void*         mapped    = nullptr;
};

struct Image {
    VkImage       handle     = VK_NULL_HANDLE;
    VkImageView   view       = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkFormat      format     = VK_FORMAT_UNDEFINED;
    VkExtent3D    extent     = {0, 0, 0};
};

struct ContextCreateInfo {
    bool                     headless        = false;
    bool                     enableValidation = true;
    int                      deviceIndex     = -1;
    std::vector<const char*> requiredInstanceExtensions;
};

class Context {
public:
    Context() = default;
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    bool initInstance(const ContextCreateInfo& info);
    bool initDevice(VkSurfaceKHR surface, const ContextCreateInfo& info);
    void shutdown();

    VkInstance       instance() const noexcept { return instance_; }
    VkPhysicalDevice physicalDevice() const noexcept { return physicalDevice_; }
    VkDevice         device() const noexcept { return device_; }
    VkQueue          queue() const noexcept { return queue_; }
    uint32_t         queueFamily() const noexcept { return queueFamily_; }
    VmaAllocator     allocator() const noexcept { return allocator_; }

    Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible);
    void   destroyBuffer(Buffer& buf);

    Image  createImage2D(uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage);
    Image  createImage3D(uint32_t w, uint32_t h, uint32_t d, VkFormat fmt, VkImageUsageFlags usage);
    void   destroyImage(Image& img);

    VkShaderModule loadShaderModule(const std::filesystem::path& spvPath);
    void           immediateSubmit(std::function<void(VkCommandBuffer)>&& recordFn);

private:
    VkInstance               instance_       = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    VkPhysicalDevice         physicalDevice_ = VK_NULL_HANDLE;
    VkDevice                 device_         = VK_NULL_HANDLE;
    VkQueue                  queue_          = VK_NULL_HANDLE;
    uint32_t                 queueFamily_    = 0;
    VmaAllocator             allocator_      = nullptr;
    VkCommandPool            immPool_        = VK_NULL_HANDLE;
    VkFence                  immFence_       = VK_NULL_HANDLE;
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace vx::gpu