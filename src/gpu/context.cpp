#include "gpu/context.h"

#include "core/gpu_shared.h"
#include "core/log.h"
#include "gpu/vma.h"

#include <VkBootstrap.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <iterator>

namespace vx::gpu {
namespace {

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

VKAPI_ATTR VkBool32 VKAPI_CALL onDebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                              VkDebugUtilsMessageTypeFlagsEXT,
                                              const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    const char* id = data->pMessageIdName ? data->pMessageIdName : "";
    if (std::strstr(id, "DEBUG-PRINTF")) {
        log::info("[printf] {}", data->pMessage);
        return VK_FALSE;
    }
    if (severity < VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) return VK_FALSE;
    // With GPU-assisted validation, the layer warns about its own settings. That is not about us.
    if (std::strstr(id, "VALIDATION-SETTINGS") || std::strstr(id, "WARNING-Setting")) return VK_FALSE;
    ++static_cast<ValidationStats*>(user)->messages;
    // Old layers repeat the id in the text, new ones do not.
    const std::string prefix = std::strstr(data->pMessage, id) ? "" : std::string(id) + ": ";
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) log::error("[validation] {}{}", prefix, data->pMessage);
    else log::warn("[validation] {}{}", prefix, data->pMessage);
    return VK_FALSE;
}

// The one place that lists what a device must have (design 7.1).
DeviceReport inspect(VkPhysicalDevice handle, VkSurfaceKHR surface) {
    DeviceReport report;
    report.handle = handle;

    VkPhysicalDeviceProperties basic;
    vkGetPhysicalDeviceProperties(handle, &basic);
    report.name = basic.deviceName;
    report.type = basic.deviceType;
    report.apiVersion = basic.apiVersion;
    report.maxStorageBufferRange = basic.limits.maxStorageBufferRange;

    const bool api13 = basic.apiVersion >= VK_API_VERSION_1_3;
    VkPhysicalDeviceVulkan13Features f13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                         .pNext = &f13};
    if (api13) {
        VkPhysicalDeviceFeatures2 features{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12};
        vkGetPhysicalDeviceFeatures2(handle, &features);
        VkPhysicalDeviceDriverProperties driver{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 properties{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
                                               .pNext = &driver};
        vkGetPhysicalDeviceProperties2(handle, &properties);
        report.driver = std::format("{} {}", driver.driverName, driver.driverInfo);
    }

    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(handle, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(handle, &familyCount, families.data());
    for (uint32_t i = 0; i < familyCount && report.queueFamily == ~0u; ++i) {
        constexpr VkQueueFlags kNeeded = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        if ((families[i].queueFlags & kNeeded) != kNeeded) continue;
        VkBool32 canPresent = VK_TRUE;
        if (surface) check(vkGetPhysicalDeviceSurfaceSupportKHR(handle, i, surface, &canPresent), "query present support");
        if (!canPresent) continue;
        report.queueFamily = i;
        report.timestamps = families[i].timestampValidBits > 0 && basic.limits.timestampPeriod > 0.0f;
    }

    report.requirements = {{"Vulkan 1.3", api13},
                           {"dynamicRendering", f13.dynamicRendering == VK_TRUE},
                           {"synchronization2", f13.synchronization2 == VK_TRUE},
                           {"scalarBlockLayout", f12.scalarBlockLayout == VK_TRUE},
                           {"shaderSampledImageArrayNonUniformIndexing", f12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE},
                           {"runtimeDescriptorArray", f12.runtimeDescriptorArray == VK_TRUE},
                           {"256 sampled images", basic.limits.maxPerStageDescriptorSampledImages >= 256},
                           {"10 storage buffers", basic.limits.maxPerStageDescriptorStorageBuffers >= 10},
                           {surface ? "graphics+compute+present queue" : "graphics+compute queue",
                            report.queueFamily != ~0u}};
    if (surface) {
        uint32_t count = 0;
        vkEnumerateDeviceExtensionProperties(handle, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> extensions(count);
        vkEnumerateDeviceExtensionProperties(handle, nullptr, &count, extensions.data());
        const bool swapchain = std::any_of(extensions.begin(), extensions.end(), [](const VkExtensionProperties& e) {
            return std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
        });
        report.requirements.push_back({VK_KHR_SWAPCHAIN_EXTENSION_NAME, swapchain});
    }
    return report;
}

} // namespace

struct Context::Bootstrap {
    vkb::Instance instance;
    vkb::Device device;
};

const char* toString(VkResult result) {
    switch (result) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    default: return "unknown VkResult";
    }
}

void check(VkResult result, const char* what) {
    if (result != VK_SUCCESS)
        throw Error(std::format("Vulkan: {} failed: {} ({})", what, toString(result), static_cast<int>(result)));
}

std::string versionString(uint32_t version) {
    return std::format("{}.{}.{}", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version),
                       VK_API_VERSION_PATCH(version));
}

Context::Context(const ContextDesc& desc)
    : bootstrap_(std::make_unique<Bootstrap>()), stats_(std::make_shared<ValidationStats>()) {
    const auto system = vkb::SystemInfo::get_system_info();
    if (!system) throw Error("no Vulkan loader found (libvulkan): " + system.error().message());

    vkb::InstanceBuilder builder;
    builder.set_app_name("voxel-app").set_engine_name("vx").require_api_version(1, 3).set_headless(true);
    for (const char* extension : desc.instanceExtensions) builder.enable_extension(extension);

    const bool wantLayer = desc.validation != Validation::Off || desc.debugPrintf;
    validationActive_ = wantLayer && system->is_layer_available(kValidationLayer) && system->debug_utils_available;
    if (wantLayer && !validationActive_)
        log::warn("{} is not installed: running without validation", kValidationLayer);
    if (validationActive_) {
        builder.enable_validation_layers();
        if (desc.validation == Validation::Sync || desc.validation == Validation::GpuAssisted)
            builder.add_validation_feature_enable(VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT);
        if (desc.debugPrintf) {
            // The layer supports either debug printf or GPU-assisted validation, not both.
            builder.add_validation_feature_enable(VK_VALIDATION_FEATURE_ENABLE_DEBUG_PRINTF_EXT);
        } else if (desc.validation == Validation::GpuAssisted) {
            builder.add_validation_feature_enable(VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT);
            builder.add_validation_feature_enable(VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_RESERVE_BINDING_SLOT_EXT);
        }
        builder.set_debug_callback(onDebugMessage)
            .set_debug_callback_user_data_pointer(stats_.get())
            .set_debug_messenger_severity(VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT |
                                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
            .set_debug_messenger_type(VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT);
    }

    auto instance = builder.build();
    if (!instance)
        throw Error(std::format("cannot create a Vulkan 1.3 instance: {}. Install or update the Vulkan loader and GPU driver.",
                                instance.error().message()));
    bootstrap_->instance = instance.value();
    if (validationActive_) {
        setObjectName_ = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
            vkGetInstanceProcAddr(this->instance(), "vkSetDebugUtilsObjectNameEXT"));
    }
}

Context::~Context() {
    if (device_) {
        vkDeviceWaitIdle(device_);
        vkDestroyCommandPool(device_, immediatePool_, nullptr);
        if (const uint32_t leaks = liveAllocations(); leaks > 0)
            log::error("{} GPU allocations were never freed", leaks);
        vmaDestroyAllocator(allocator_);
        vkb::destroy_device(bootstrap_->device);
    }
    vkb::destroy_instance(bootstrap_->instance);
}

VkInstance Context::instance() const {
    return bootstrap_->instance.instance;
}

std::vector<DeviceReport> Context::enumerateDevices(VkSurfaceKHR surface) const {
    uint32_t count = 0;
    check(vkEnumeratePhysicalDevices(instance(), &count, nullptr), "enumerate devices");
    std::vector<VkPhysicalDevice> handles(count);
    check(vkEnumeratePhysicalDevices(instance(), &count, handles.data()), "enumerate devices");
    std::vector<DeviceReport> reports;
    std::transform(handles.begin(), handles.end(), std::back_inserter(reports),
                   [&](VkPhysicalDevice handle) { return inspect(handle, surface); });
    return reports;
}

void Context::selectDevice(VkSurfaceKHR surface, std::string_view request) {
    const std::vector<DeviceReport> devices = enumerateDevices(surface);
    choice_ = chooseDevice(devices, request);
    report_ = devices[choice_.index];
    log::info("device: {} ({}, {})", report_.name, toString(report_.type), choice_.reason);
    if (!choice_.warning.empty()) log::warn("{}", choice_.warning);

    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(report_.handle, &properties);
    limits_ = properties.limits;

    VkPhysicalDeviceVulkan13Features f13{};
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12{};
    f12.scalarBlockLayout = VK_TRUE;
    f12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    f12.runtimeDescriptorArray = VK_TRUE;

    vkb::PhysicalDeviceSelector selector(bootstrap_->instance);
    selector.set_minimum_version(1, 3).set_required_features_13(f13).set_required_features_12(f12);
    selector.require_present(surface != VK_NULL_HANDLE);
    if (surface) selector.set_surface(surface);
    const auto candidates = selector.select_devices();
    if (!candidates) throw Error("device selection failed: " + candidates.error().message());
    const auto chosen = std::find_if(candidates->begin(), candidates->end(), [&](const vkb::PhysicalDevice& d) {
        return d.physical_device == report_.handle;
    });
    if (chosen == candidates->end()) throw Error("device selection failed: " + report_.name + " was rejected");
    vkb::PhysicalDevice physicalDevice = *chosen;
    VkPhysicalDeviceFeatures anisotropy{};
    anisotropy.samplerAnisotropy = VK_TRUE;
    maxAnisotropy_ = physicalDevice.enable_features_if_present(anisotropy) ? limits_.maxSamplerAnisotropy : 1.0f;
    const bool memoryBudget = physicalDevice.enable_extension_if_present(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    vkb::DeviceBuilder builder(physicalDevice);
    builder.custom_queue_setup({vkb::CustomQueueDescription(report_.queueFamily, std::vector<float>{1.0f})});
    auto device = builder.build();
    if (!device) throw Error("cannot create the Vulkan device: " + device.error().message());
    bootstrap_->device = device.value();
    device_ = bootstrap_->device.device;
    vkGetDeviceQueue(device_, report_.queueFamily, 0, &queue_);

    VmaAllocatorCreateInfo allocatorInfo{};
    allocatorInfo.flags = memoryBudget ? VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT : 0;
    allocatorInfo.physicalDevice = report_.handle;
    allocatorInfo.device = device_;
    allocatorInfo.instance = instance();
    allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
    check(vmaCreateAllocator(&allocatorInfo, &allocator_), "create memory allocator");

    VkCommandPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolInfo.queueFamilyIndex = report_.queueFamily;
    check(vkCreateCommandPool(device_, &poolInfo, nullptr, &immediatePool_), "create command pool");
    setName(VK_OBJECT_TYPE_COMMAND_POOL, immediatePool_, "immediate commands");
    setName(VK_OBJECT_TYPE_QUEUE, queue_, "main queue");
}

MemoryUsage Context::memoryUsage() const {
    const VkPhysicalDeviceMemoryProperties* memory = nullptr;
    vmaGetMemoryProperties(allocator_, &memory);
    VmaBudget budgets[VK_MAX_MEMORY_HEAPS];
    vmaGetHeapBudgets(allocator_, budgets);
    MemoryUsage usage;
    for (uint32_t heap = 0; heap < memory->memoryHeapCount; ++heap) {
        if (!(memory->memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
        usage.used += budgets[heap].statistics.allocationBytes;
        usage.budget += budgets[heap].budget;
    }
    return usage;
}

uint32_t Context::liveAllocations() const {
    if (!allocator_) return 0;
    VmaTotalStatistics statistics;
    vmaCalculateStatistics(allocator_, &statistics);
    return statistics.total.statistics.allocationCount;
}

void Context::waitIdle() const {
    check(vkDeviceWaitIdle(device_), "wait for the device");
}

void Context::submitImmediate(const std::function<void(VkCommandBuffer)>& record) {
    VkCommandBufferAllocateInfo allocateInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateInfo.commandPool = immediatePool_;
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(device_, &allocateInfo, &cmd), "allocate command buffer");

    VkCommandBufferBeginInfo beginInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(cmd, &beginInfo), "begin command buffer");
    record(cmd);
    check(vkEndCommandBuffer(cmd), "end command buffer");

    const VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence handle = VK_NULL_HANDLE;
    check(vkCreateFence(device_, &fenceInfo, nullptr, &handle), "create fence");
    const UniqueFence fence(device_, handle);

    VkCommandBufferSubmitInfo cmdInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cmdInfo.commandBuffer = cmd;
    VkSubmitInfo2 submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &cmdInfo;
    check(vkQueueSubmit2(queue_, 1, &submit, fence.get()), "submit");
    check(vkWaitForFences(device_, 1, &handle, VK_TRUE, UINT64_MAX), "wait for fence");
    vkFreeCommandBuffers(device_, immediatePool_, 1, &cmd);
}

void Context::setName(VkObjectType type, uint64_t handle, const std::string& name) const {
    if (!setObjectName_ || handle == 0) return;
    VkDebugUtilsObjectNameInfoEXT info{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = name.c_str();
    setObjectName_(device_, &info);
}

} // namespace vx::gpu
