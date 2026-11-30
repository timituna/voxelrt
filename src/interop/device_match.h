#pragma once
#include <string>

namespace interop {

// M0 device-matching check: the Vulkan device that presents must be the same
// GPU that CUDA renders on, otherwise external-memory interop cannot work.
struct DeviceMatchReport {
    bool cudaAvailable = false;
    bool vulkanAvailable = false;
    bool matched = false;
    std::string cudaName;
    std::string vulkanName;
    std::string cudaUuid;
    std::string vulkanUuid;
    std::string detail;
};

DeviceMatchReport matchCudaVulkanDevices();

}  // namespace interop
