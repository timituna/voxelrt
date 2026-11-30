#include "interop/device_match.h"

#include "present/vk/vk_common.h"

#include <cuda_runtime.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

namespace interop {
namespace {

std::string uuidToString(const std::array<uint8_t, 16>& uuid) {
    std::string out;
    char buf[4] = {};
    for (size_t i = 0; i < uuid.size(); ++i) {
        std::snprintf(buf, sizeof(buf), "%02x", uuid[i]);
        out += buf;
        if (i == 3 || i == 5 || i == 7 || i == 9) out += '-';
    }
    return out;
}

}  // namespace

DeviceMatchReport matchCudaVulkanDevices() {
    DeviceMatchReport report;

    int cudaDeviceCount = 0;
    if (cudaGetDeviceCount(&cudaDeviceCount) == cudaSuccess && cudaDeviceCount > 0) {
        cudaDeviceProp props{};
        if (cudaGetDeviceProperties(&props, 0) == cudaSuccess) {
            report.cudaAvailable = true;
            report.cudaName = props.name;
            std::array<uint8_t, 16> uuid{};
            for (int i = 0; i < 16; ++i) uuid[static_cast<size_t>(i)] = static_cast<uint8_t>(props.uuid.bytes[i]);
            report.cudaUuid = uuidToString(uuid);

            auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
                vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
            uint32_t loaderVersion = VK_API_VERSION_1_0;
            if (enumerateVersion != nullptr) enumerateVersion(&loaderVersion);

            VkApplicationInfo appInfo{};
            appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
            appInfo.pApplicationName = "voxelrt-device-match";
            appInfo.apiVersion = std::min(loaderVersion, VRT_VULKAN_TARGET_API);
            VkInstanceCreateInfo instanceInfo{};
            instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
            instanceInfo.pApplicationInfo = &appInfo;
            VkInstance instance = VK_NULL_HANDLE;
            if (vkCreateInstance(&instanceInfo, nullptr, &instance) == VK_SUCCESS) {
                uint32_t count = 0;
                if (vkEnumeratePhysicalDevices(instance, &count, nullptr) == VK_SUCCESS && count > 0) {
                    std::vector<VkPhysicalDevice> devices(count);
                    if (vkEnumeratePhysicalDevices(instance, &count, devices.data()) == VK_SUCCESS) {
                        report.vulkanAvailable = true;
                        for (VkPhysicalDevice device : devices) {
                            VkPhysicalDeviceIDProperties idProps{};
                            idProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
                            VkPhysicalDeviceProperties2 props2{};
                            props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
                            props2.pNext = &idProps;
                            vkGetPhysicalDeviceProperties2(device, &props2);
                            std::array<uint8_t, 16> vkUuid{};
                            std::memcpy(vkUuid.data(), idProps.deviceUUID, 16);
                            if (report.vulkanUuid.empty()) {
                                report.vulkanName = props2.properties.deviceName;
                                report.vulkanUuid = uuidToString(vkUuid);
                            }
                            if (vkUuid == uuid) {
                                report.matched = true;
                                report.vulkanName = props2.properties.deviceName;
                                report.vulkanUuid = uuidToString(vkUuid);
                                break;
                            }
                        }
                    }
                }
                vkDestroyInstance(instance, nullptr);
            } else {
                report.detail = "vkCreateInstance failed";
            }
        }
    } else {
        cudaGetLastError();
        report.detail = "no CUDA device";
    }
    return report;
}

}  // namespace interop
