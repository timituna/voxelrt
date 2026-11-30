#include "present/vk/vk_probe.h"

#include "present/vk/vk_common.h"

#include <algorithm>
#include <cstring>

namespace present::vk {
namespace {

const char* resultString(VkResult result) {
    switch (result) {
        case VK_SUCCESS: return "VK_SUCCESS";
        case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
        case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
        default: return "VK_OTHER_ERROR";
    }
}

bool hasLayer(const char* name) {
    uint32_t count = 0;
    if (vkEnumerateInstanceLayerProperties(&count, nullptr) != VK_SUCCESS) return false;
    std::vector<VkLayerProperties> layers(count);
    if (vkEnumerateInstanceLayerProperties(&count, layers.data()) != VK_SUCCESS) return false;
    for (const auto& layer : layers) {
        if (std::strcmp(layer.layerName, name) == 0) return true;
    }
    return false;
}

bool hasExtension(const std::vector<VkExtensionProperties>& extensions, const char* name) {
    for (const auto& ext : extensions) {
        if (std::strcmp(ext.extensionName, name) == 0) return true;
    }
    return false;
}

std::vector<VkExtensionProperties> enumerateInstanceExtensions() {
    uint32_t count = 0;
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS) return {};
    std::vector<VkExtensionProperties> extensions(count);
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data()) != VK_SUCCESS) {
        return {};
    }
    return extensions;
}

std::vector<VkExtensionProperties> enumerateDeviceExtensions(VkPhysicalDevice device) {
    uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr) != VK_SUCCESS) return {};
    std::vector<VkExtensionProperties> extensions(count);
    if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data()) !=
        VK_SUCCESS) {
        return {};
    }
    return extensions;
}

}  // namespace

VkProbeReport probeVulkan() {
    VkProbeReport report;

    auto enumerateVersion =
        reinterpret_cast<PFN_vkEnumerateInstanceVersion>(vkGetInstanceProcAddr(nullptr,
                                                                              "vkEnumerateInstanceVersion"));
    if (enumerateVersion == nullptr) {
        report.error = "loader does not export vkEnumerateInstanceVersion";
        return report;
    }
    if (enumerateVersion(&report.loaderApiVersion) != VK_SUCCESS) {
        report.error = "vkEnumerateInstanceVersion failed";
        return report;
    }
    report.loaderAvailable = true;

    const uint32_t requested = std::min(report.loaderApiVersion, VRT_VULKAN_TARGET_API);
    report.instanceApiVersion = requested;

    std::vector<const char*> layers;
    const bool wantValidation =
#ifdef VRT_VK_VALIDATION
        true;
#else
        false;
#endif
    if (wantValidation && hasLayer("VK_LAYER_KHRONOS_validation")) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        report.validationLayerEnabled = true;
    }

    std::vector<const char*> extensions;
    const auto available = enumerateInstanceExtensions();
    if (hasExtension(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "voxelrt-probe";
    appInfo.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    appInfo.pEngineName = "voxelrt";
    appInfo.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    appInfo.apiVersion = requested;

    VkInstanceCreateInfo instanceInfo{};
    instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceInfo.pApplicationInfo = &appInfo;
    instanceInfo.enabledLayerCount = static_cast<uint32_t>(layers.size());
    instanceInfo.ppEnabledLayerNames = layers.data();
    instanceInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    instanceInfo.ppEnabledExtensionNames = extensions.data();

    VkInstance instance = VK_NULL_HANDLE;
    const VkResult createResult = vkCreateInstance(&instanceInfo, nullptr, &instance);
    if (createResult != VK_SUCCESS) {
        report.error = std::string("vkCreateInstance: ") + resultString(createResult);
        return report;
    }
    report.instanceCreated = true;

    uint32_t deviceCount = 0;
    const VkResult enumResult = vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);
    if (enumResult != VK_SUCCESS) {
        report.error = std::string("vkEnumeratePhysicalDevices: ") + resultString(enumResult);
    } else if (deviceCount > 0) {
        std::vector<VkPhysicalDevice> devices(deviceCount);
        if (vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data()) == VK_SUCCESS) {
            for (VkPhysicalDevice physicalDevice : devices) {
                VkPhysicalDeviceIDProperties idProps{};
                idProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
                VkPhysicalDeviceProperties2 props2{};
                props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
                props2.pNext = &idProps;
                vkGetPhysicalDeviceProperties2(physicalDevice, &props2);

                VkPhysicalDeviceVulkan12Features features12{};
                features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
                VkPhysicalDeviceFeatures2 features2{};
                features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
                features2.pNext = &features12;
                vkGetPhysicalDeviceFeatures2(physicalDevice, &features2);

                const auto deviceExtensions = enumerateDeviceExtensions(physicalDevice);
                const bool hasMemoryFd = hasExtension(deviceExtensions, "VK_KHR_external_memory_fd");
                const bool hasSemaphoreFd =
                    hasExtension(deviceExtensions, "VK_KHR_external_semaphore_fd");

                VkPhysicalDeviceExternalBufferInfo bufferInfo{};
                bufferInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO;
                bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
                bufferInfo.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
                VkExternalBufferProperties bufferProps{};
                bufferProps.sType = VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES;
                vkGetPhysicalDeviceExternalBufferProperties(physicalDevice, &bufferInfo,
                                                            &bufferProps);
                const bool exportable =
                    (bufferProps.externalMemoryProperties.externalMemoryFeatures &
                     VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT) != 0;

                VkPhysicalDeviceExternalSemaphoreInfo semaphoreInfo{};
                semaphoreInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO;
                semaphoreInfo.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
                VkExternalSemaphoreProperties semaphoreProps{};
                semaphoreProps.sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES;
                vkGetPhysicalDeviceExternalSemaphoreProperties(physicalDevice, &semaphoreInfo,
                                                               &semaphoreProps);
                const bool semaphoreExportable =
                    (semaphoreProps.exportFromImportedHandleTypes &
                     VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT) != 0;

                VkDeviceProbe device;
                device.name = props2.properties.deviceName;
                device.apiVersion = props2.properties.apiVersion;
                device.driverVersion = props2.properties.driverVersion;
                device.vendorId = props2.properties.vendorID;
                device.deviceType = static_cast<uint32_t>(props2.properties.deviceType);
                std::memcpy(device.uuid.data(), idProps.deviceUUID, 16);
                device.externalMemoryFd = hasMemoryFd && exportable;
                device.externalSemaphoreFd = hasSemaphoreFd && semaphoreExportable;
                device.timelineSemaphore = features12.timelineSemaphore == VK_TRUE;
                report.devices.push_back(std::move(device));
            }
        }
    }

    vkDestroyInstance(instance, nullptr);
    return report;
}

}  // namespace present::vk
