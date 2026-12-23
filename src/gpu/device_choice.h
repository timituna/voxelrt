// Which GPU do we run on (design 7.1)? Pure logic, separate from Context so that it can be tested.
#pragma once

#include "gpu/vk.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vx::gpu {

struct DeviceReport { // one physical device, as printed by --self-test
    VkPhysicalDevice handle = VK_NULL_HANDLE;
    std::string name;
    std::string driver;
    VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    uint32_t apiVersion = 0;
    uint32_t maxStorageBufferRange = 0; // bytes; all voxels share one buffer
    bool timestamps = false;
    uint32_t queueFamily = ~0u; // graphics + compute (+ present when windowed)

    struct Requirement {
        const char* name;
        bool met;
    };
    std::vector<Requirement> requirements;

    bool isSuitable() const;
    std::string missing() const; // comma-separated unmet requirements
};

const char* toString(VkPhysicalDeviceType type);

struct DeviceChoice {
    std::size_t index = 0;
    std::string reason;
    std::string warning; // set when the choice will be slow
};

// `request` is empty (automatic), an index, or part of a device name. Automatic selection prefers
// discrete over integrated over virtual GPUs; a CPU implementation (lavapipe) is only chosen when
// there is nothing else. Throws Error with a full diagnostic if nothing fits.
DeviceChoice chooseDevice(const std::vector<DeviceReport>& devices, std::string_view request);

} // namespace vx::gpu
