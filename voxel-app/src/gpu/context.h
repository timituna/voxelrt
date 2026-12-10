#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include "gpu/resources.h"

// The GPU context (design §6.1): instance, device selection, one graphics+compute
// queue, VMA, one-shot submits and shader loading. vk-bootstrap stays inside
// this module's .cpp files.
namespace vx::gpu {

struct ContextOptions {
    bool validation = false;       // validation + synchronization validation
    bool headless = false;         // no surface, no swapchain extension
    std::vector<std::string> instanceExtensions;  // e.g. from SDL_Vulkan_GetInstanceExtensions
    std::string device;            // "" = automatic, else an index or part of the name
};

struct DeviceDescription {
    std::string name;
    std::string type;  // discrete / integrated / virtual / cpu / other
    uint32_t apiVersion = 0;
    std::string driverVersion;
    bool suitable = false;   // Vulkan 1.3 + required features
    std::string missing;     // why not, if !suitable
    uint32_t maxImageDimension2D = 0;
    bool timestamps = false;
};

class Swapchain;

class Context {
public:
    explicit Context(const ContextOptions& options);  // creates the instance
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    // Second half of init (design §6.1): after the surface exists. `surface`
    // may be VK_NULL_HANDLE in headless mode.
    void selectDevice(VkSurfaceKHR surface);

    // Every physical device with the reason it is or is not usable.
    std::vector<DeviceDescription> describeDevices() const;
    // Why the selected device was chosen (for --self-test and the log).
    const std::string& selectionReason() const;

    VkInstance instance() const;
    VkPhysicalDevice physicalDevice() const;
    VkDevice device() const;
    VkQueue queue() const;
    uint32_t queueFamily() const;
    VmaAllocator allocator() const;
    const DeviceDescription& deviceInfo() const;
    float timestampPeriodNs() const;
    bool timestampsSupported() const;

    // Number of validation warnings/errors reported so far (0 = validation-clean).
    static uint32_t validationMessageCount();

    void immediateSubmit(const std::function<void(VkCommandBuffer)>& record);
    VkShaderModule loadShaderModule(const std::filesystem::path& spirvPath) const;
    void setName(VkObjectType type, uint64_t handle, const char* name) const;

    Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, MemoryKind kind) const;
    Image createImage(VkExtent2D extent, VkFormat format, VkImageUsageFlags usage) const;

    struct Impl;  // vk-bootstrap objects; defined in context.cpp

private:
    friend class Swapchain;
    std::unique_ptr<Impl> impl_;
};

class Swapchain {
public:
    // vsync: FIFO; otherwise MAILBOX, falling back to IMMEDIATE, then FIFO.
    Swapchain(Context& context, VkSurfaceKHR surface, VkExtent2D extent, bool vsync);
    ~Swapchain();
    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    void recreate(VkExtent2D extent);  // waits for the device to be idle

    VkSwapchainKHR handle() const;
    VkFormat format() const;
    VkExtent2D extent() const;
    uint32_t imageCount() const;
    uint32_t minImageCount() const;
    VkImage image(uint32_t i) const;
    VkImageView view(uint32_t i) const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace vx::gpu
