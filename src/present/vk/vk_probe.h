#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace present::vk {

struct VkDeviceProbe {
    std::string name;
    uint32_t apiVersion = 0;
    uint32_t driverVersion = 0;
    uint32_t vendorId = 0;
    uint32_t deviceType = 0;  // VkPhysicalDeviceType value (no Vulkan headers in this header)
    std::array<uint8_t, 16> uuid{};
    bool externalMemoryFd = false;
    bool externalSemaphoreFd = false;
    bool timelineSemaphore = false;
};

struct VkProbeReport {
    bool loaderAvailable = false;
    uint32_t loaderApiVersion = 0;
    bool instanceCreated = false;
    uint32_t instanceApiVersion = 0;
    bool validationLayerEnabled = false;
    std::string error;
    std::vector<VkDeviceProbe> devices;
};

// Creates a temporary instance, enumerates devices and interop capabilities,
// then destroys everything. Requires no window.
VkProbeReport probeVulkan();

}  // namespace present::vk
