// gpu::Context: instance, device, queue and allocator (design 6.1). One per process.
//
// Two-step start-up, because the surface needs an instance and the device needs the surface:
//     Context context(desc);                  // instance (+ validation)
//     VkSurfaceKHR s = window.createSurface(context.instance());   // or VK_NULL_HANDLE when headless
//     context.selectDevice(s, "");            // device, queue, allocator
#pragma once

#include "gpu/device_choice.h"
#include "gpu/vk.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct VmaAllocator_T; // VMA stays inside vx_gpu

namespace vx::gpu {

enum class Validation { Off, Core, Sync, GpuAssisted };

struct ContextDesc {
    Validation validation = Validation::Off;
    bool debugPrintf = false;                    // needs the validation layer
    std::vector<const char*> instanceExtensions; // from the window system; empty when headless
};

struct ValidationStats { // outlives the Context, so that messages from its destructor are counted
    std::atomic<uint32_t> messages = 0;
};

struct MemoryUsage {
    uint64_t used = 0, budget = 0; // bytes of device-local memory
};

class Context {
public:
    explicit Context(const ContextDesc& desc);
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    std::vector<DeviceReport> enumerateDevices(VkSurfaceKHR surface) const;
    void selectDevice(VkSurfaceKHR surface, std::string_view request);

    VkInstance instance() const;
    VkPhysicalDevice physicalDevice() const { return report_.handle; }
    VkDevice device() const { return device_; }
    VkQueue queue() const { return queue_; } // graphics + compute + present; the only one we use
    uint32_t queueFamily() const { return report_.queueFamily; }
    VmaAllocator_T* allocator() const { return allocator_; }

    const DeviceReport& deviceReport() const { return report_; }
    const DeviceChoice& deviceChoice() const { return choice_; }
    const VkPhysicalDeviceLimits& limits() const { return limits_; }
    float maxAnisotropy() const { return maxAnisotropy_; } // of samplers; 1 = there is none
    MemoryUsage memoryUsage() const;
    uint32_t liveAllocations() const; // 0 once everything created from this Context is gone

    bool validationActive() const { return validationActive_; }
    std::shared_ptr<const ValidationStats> validationStats() const { return stats_; }

    void waitIdle() const;
    // Records, submits and waits. For start-up, full uploads and readback, never inside a frame.
    void submitImmediate(const std::function<void(VkCommandBuffer)>& record);

    // Names show up in validation messages, RenderDoc and Nsight. No-op without VK_EXT_debug_utils.
    void setName(VkObjectType type, uint64_t handle, const std::string& name) const;
    template <class Handle> void setName(VkObjectType type, Handle handle, const std::string& name) const {
        setName(type, reinterpret_cast<uint64_t>(handle), name);
    }

private:
    struct Bootstrap; // the vk-bootstrap objects
    std::unique_ptr<Bootstrap> bootstrap_;
    std::shared_ptr<ValidationStats> stats_;
    bool validationActive_ = false;

    DeviceReport report_;
    DeviceChoice choice_;
    float maxAnisotropy_ = 1.0f;
    VkPhysicalDeviceLimits limits_{};
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    VmaAllocator_T* allocator_ = nullptr;
    VkCommandPool immediatePool_ = VK_NULL_HANDLE;
    PFN_vkSetDebugUtilsObjectNameEXT setObjectName_ = nullptr;
};

std::string versionString(uint32_t version);

} // namespace vx::gpu
