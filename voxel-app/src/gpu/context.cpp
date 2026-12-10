#include "gpu/context.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <stdexcept>

#include <VkBootstrap.h>

namespace vx::gpu {
namespace {

std::atomic<uint32_t> gValidationMessages{0};

VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data,
                                             void*) {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        ++gValidationMessages;
        std::fprintf(stderr, "[vulkan] %s\n", data->pMessage);
    }
    return VK_FALSE;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

const char* typeName(VkPhysicalDeviceType t) {
    switch (t) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discrete";
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated";
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual";
        case VK_PHYSICAL_DEVICE_TYPE_CPU: return "cpu";
        default: return "other";
    }
}

int typeRank(const std::string& type) {
    if (type == "discrete") return 0;
    if (type == "integrated") return 1;
    if (type == "virtual") return 2;
    if (type == "other") return 3;
    return 4;  // cpu (lavapipe) is never preferred over hardware
}

}  // namespace

struct Context::Impl {
    ContextOptions options;
    vkb::Instance instance;
    vkb::PhysicalDevice physical;
    vkb::Device device;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VmaAllocator allocator = nullptr;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    DeviceDescription info;
    std::string reason;
    float timestampPeriod = 1.0f;
    bool timestamps = false;
    PFN_vkSetDebugUtilsObjectNameEXT setObjectName = nullptr;
};

Context::Context(const ContextOptions& options) : impl_(std::make_unique<Impl>()) {
    impl_->options = options;
    vkb::InstanceBuilder builder;
    builder.set_app_name("voxel-app").require_api_version(1, 3, 0);
    if (options.headless) builder.set_headless(true);
    for (const std::string& ext : options.instanceExtensions) builder.enable_extension(ext.c_str());
    if (options.validation) {
        builder.request_validation_layers(true)
            .set_debug_callback(debugCallback)
            .set_debug_messenger_severity(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
            .add_validation_feature_enable(VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT);
    }
    auto result = builder.build();
    if (!result && options.validation) {
        // Design §7.1: a missing validation layer is a warning, not a failure.
        std::fprintf(stderr, "[warn] validation unavailable (%s); continuing without it\n",
                     result.error().message().c_str());
        vkb::InstanceBuilder plain;
        plain.set_app_name("voxel-app").require_api_version(1, 3, 0);
        if (options.headless) plain.set_headless(true);
        for (const std::string& ext : options.instanceExtensions) plain.enable_extension(ext.c_str());
        result = plain.build();
    }
    if (!result) throw std::runtime_error("Vulkan instance: " + result.error().message());
    impl_->instance = result.value();
}

Context::~Context() {
    if (impl_->device.device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(impl_->device.device);
        if (impl_->fence) vkDestroyFence(impl_->device.device, impl_->fence, nullptr);
        if (impl_->pool) vkDestroyCommandPool(impl_->device.device, impl_->pool, nullptr);
        if (impl_->allocator) vmaDestroyAllocator(impl_->allocator);
        vkb::destroy_device(impl_->device);
    }
    vkb::destroy_instance(impl_->instance);
}

std::vector<DeviceDescription> Context::describeDevices() const {
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(impl_->instance.instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(impl_->instance.instance, &count, devices.data());
    std::vector<DeviceDescription> out;
    for (VkPhysicalDevice pd : devices) {
        VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
        vkGetPhysicalDeviceProperties2(pd, &props);
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                             &f13};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12};
        vkGetPhysicalDeviceFeatures2(pd, &features);

        DeviceDescription d;
        d.name = props.properties.deviceName;
        d.type = typeName(props.properties.deviceType);
        d.apiVersion = props.properties.apiVersion;
        d.driverVersion = std::string(driver.driverName) + " " + driver.driverInfo;
        d.maxImageDimension2D = props.properties.limits.maxImageDimension2D;
        d.timestamps = props.properties.limits.timestampComputeAndGraphics == VK_TRUE;
        std::string missing;
        if (d.apiVersion < VK_API_VERSION_1_3) missing += " Vulkan-1.3";
        if (!f13.dynamicRendering) missing += " dynamicRendering";
        if (!f13.synchronization2) missing += " synchronization2";
        if (!f12.scalarBlockLayout) missing += " scalarBlockLayout";
        d.suitable = missing.empty();
        d.missing = missing.empty() ? "" : "missing:" + missing;
        out.push_back(std::move(d));
    }
    return out;
}

void Context::selectDevice(VkSurfaceKHR surface) {
    const std::vector<DeviceDescription> all = describeDevices();
    int chosen = -1;
    const std::string& pref = impl_->options.device;
    if (!pref.empty()) {
        const bool numeric = std::all_of(pref.begin(), pref.end(),
                                         [](unsigned char c) { return std::isdigit(c); });
        for (size_t i = 0; i < all.size(); ++i) {
            const bool match = numeric ? std::to_string(i) == pref
                                       : lower(all[i].name).find(lower(pref)) != std::string::npos;
            if (match) {
                chosen = static_cast<int>(i);
                break;
            }
        }
        if (chosen < 0) throw std::runtime_error("no Vulkan device matches --device " + pref);
        if (!all[chosen].suitable) {
            throw std::runtime_error(all[chosen].name + " is not usable: " + all[chosen].missing);
        }
        impl_->reason = "requested with --device " + pref;
    } else {
        for (size_t i = 0; i < all.size(); ++i) {
            if (!all[i].suitable) continue;
            if (chosen < 0 || typeRank(all[i].type) < typeRank(all[chosen].type)) {
                chosen = static_cast<int>(i);
            }
        }
        if (chosen < 0) {
            std::string list;
            for (const auto& d : all) list += "\n  " + d.name + ": " + d.missing;
            throw std::runtime_error("no Vulkan 1.3 device with the required features:" + list);
        }
        impl_->reason = "best suitable device type (" + all[chosen].type + ")";
    }

    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    f12.scalarBlockLayout = VK_TRUE;
    vkb::PhysicalDeviceSelector selector(impl_->instance);
    selector.set_minimum_version(1, 3).set_required_features_13(f13).set_required_features_12(f12);
    if (surface != VK_NULL_HANDLE) {
        selector.set_surface(surface).add_required_extension(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    } else {
        selector.require_present(false);
    }
    auto candidates = selector.select_devices();
    if (!candidates) throw std::runtime_error("device selection: " + candidates.error().message());
    bool found = false;
    for (const vkb::PhysicalDevice& pd : candidates.value()) {
        if (pd.name == all[chosen].name) {
            impl_->physical = pd;
            found = true;
            break;
        }
    }
    if (!found) {
        throw std::runtime_error(all[chosen].name + " cannot present to this window or lacks features");
    }

    auto built = vkb::DeviceBuilder(impl_->physical).build();
    if (!built) throw std::runtime_error("device creation: " + built.error().message());
    impl_->device = built.value();
    auto queue = impl_->device.get_queue(vkb::QueueType::graphics);
    auto family = impl_->device.get_queue_index(vkb::QueueType::graphics);
    if (!queue || !family) throw std::runtime_error("no graphics queue");
    impl_->queue = queue.value();
    impl_->family = family.value();
    // Design §6.1: one queue does compute, graphics and present.
    if (!(impl_->device.queue_families[impl_->family].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
        throw std::runtime_error("graphics queue cannot run compute");
    }
    if (surface != VK_NULL_HANDLE) {
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(impl_->physical.physical_device, impl_->family, surface,
                                             &present);
        if (!present) throw std::runtime_error("graphics queue cannot present to this window");
    }

    impl_->info = all[chosen];
    impl_->timestampPeriod = impl_->physical.properties.limits.timestampPeriod;
    impl_->timestamps = impl_->physical.properties.limits.timestampComputeAndGraphics == VK_TRUE &&
                        impl_->device.queue_families[impl_->family].timestampValidBits > 0;
    impl_->setObjectName = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetDeviceProcAddr(impl_->device.device, "vkSetDebugUtilsObjectNameEXT"));

    VmaAllocatorCreateInfo vma{};
    vma.vulkanApiVersion = VK_API_VERSION_1_3;
    vma.instance = impl_->instance.instance;
    vma.physicalDevice = impl_->physical.physical_device;
    vma.device = impl_->device.device;
    check(vmaCreateAllocator(&vma, &impl_->allocator), "vmaCreateAllocator");

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = impl_->family;
    check(vkCreateCommandPool(device(), &poolInfo, nullptr, &impl_->pool), "vkCreateCommandPool");
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    check(vkCreateFence(device(), &fenceInfo, nullptr, &impl_->fence), "vkCreateFence");
}

VkDevice Context::device() const { return impl_->device.device; }

const std::string& Context::selectionReason() const { return impl_->reason; }
VkInstance Context::instance() const { return impl_->instance.instance; }
VkPhysicalDevice Context::physicalDevice() const { return impl_->physical.physical_device; }
VkQueue Context::queue() const { return impl_->queue; }
uint32_t Context::queueFamily() const { return impl_->family; }
VmaAllocator Context::allocator() const { return impl_->allocator; }
const DeviceDescription& Context::deviceInfo() const { return impl_->info; }
float Context::timestampPeriodNs() const { return impl_->timestampPeriod; }
bool Context::timestampsSupported() const { return impl_->timestamps; }
uint32_t Context::validationMessageCount() { return gValidationMessages.load(); }

void Context::immediateSubmit(const std::function<void(VkCommandBuffer)>& record) {
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = impl_->pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(device(), &alloc, &cmd), "vkAllocateCommandBuffers");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(cmd, &begin), "vkBeginCommandBuffer");
    record(cmd);
    check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");
    VkCommandBufferSubmitInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cmdInfo.commandBuffer = cmd;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &cmdInfo;
    check(vkResetFences(device(), 1, &impl_->fence), "vkResetFences");
    check(vkQueueSubmit2(impl_->queue, 1, &submit, impl_->fence), "vkQueueSubmit2");
    check(vkWaitForFences(device(), 1, &impl_->fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    vkFreeCommandBuffers(device(), impl_->pool, 1, &cmd);
}

VkShaderModule Context::loadShaderModule(const std::filesystem::path& path) const {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("cannot open shader " + path.string());
    const std::streamsize size = file.tellg();
    if (size <= 0 || size % 4 != 0) throw std::runtime_error("bad SPIR-V file " + path.string());
    std::vector<uint32_t> code(static_cast<size_t>(size) / 4);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(code.data()), size);
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = static_cast<size_t>(size);
    info.pCode = code.data();
    VkShaderModule module = VK_NULL_HANDLE;
    check(vkCreateShaderModule(device(), &info, nullptr, &module), "vkCreateShaderModule");
    return module;
}

void Context::setName(VkObjectType type, uint64_t handle, const char* name) const {
    if (impl_->setObjectName == nullptr) return;
    VkDebugUtilsObjectNameInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = name;
    impl_->setObjectName(device(), &info);
}

Buffer Context::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, MemoryKind kind) const {
    return Buffer(impl_->allocator, size, usage, kind);
}

Image Context::createImage(VkExtent2D extent, VkFormat format, VkImageUsageFlags usage) const {
    return Image(impl_->allocator, device(), extent, format, usage);
}

// ---- Swapchain --------------------------------------------------------------------------

struct Swapchain::Impl {
    Context& context;
    VkSurfaceKHR surface;
    bool vsync;
    vkb::Swapchain swapchain;
    std::vector<VkImage> images;
    std::vector<VkImageView> views;

    void build(VkExtent2D extent) {
        vkb::SwapchainBuilder builder(context.impl_->device, surface);
        builder.set_desired_format({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
            .add_fallback_format({VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
            .set_desired_extent(extent.width, extent.height)
            .set_old_swapchain(swapchain);
        if (vsync) {
            builder.set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR);
        } else {
            builder.set_desired_present_mode(VK_PRESENT_MODE_MAILBOX_KHR)
                .add_fallback_present_mode(VK_PRESENT_MODE_IMMEDIATE_KHR)
                .add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR);
        }
        auto result = builder.build();
        if (!result) throw std::runtime_error("swapchain: " + result.error().message());
        destroyViews();
        vkb::destroy_swapchain(swapchain);
        swapchain = result.value();
        images = swapchain.get_images().value();
        views = swapchain.get_image_views().value();
        if (swapchain.image_format != VK_FORMAT_B8G8R8A8_UNORM &&
            swapchain.image_format != VK_FORMAT_R8G8B8A8_UNORM) {
            std::fprintf(stderr, "[warn] swapchain format %d is not UNORM; colors may be off\n",
                         static_cast<int>(swapchain.image_format));
        }
    }
    void destroyViews() {
        if (!views.empty()) swapchain.destroy_image_views(views);
        views.clear();
    }
};

Swapchain::Swapchain(Context& context, VkSurfaceKHR surface, VkExtent2D extent, bool vsync)
    : impl_(std::make_unique<Impl>(Impl{context, surface, vsync, {}, {}, {}})) {
    impl_->build(extent);
}

Swapchain::~Swapchain() {
    vkDeviceWaitIdle(impl_->context.device());
    impl_->destroyViews();
    vkb::destroy_swapchain(impl_->swapchain);
}

void Swapchain::recreate(VkExtent2D extent) {
    vkDeviceWaitIdle(impl_->context.device());
    impl_->build(extent);
}

VkSwapchainKHR Swapchain::handle() const { return impl_->swapchain.swapchain; }
VkFormat Swapchain::format() const { return impl_->swapchain.image_format; }
VkExtent2D Swapchain::extent() const { return impl_->swapchain.extent; }
uint32_t Swapchain::imageCount() const { return static_cast<uint32_t>(impl_->images.size()); }
uint32_t Swapchain::minImageCount() const { return impl_->swapchain.requested_min_image_count; }
VkImage Swapchain::image(uint32_t i) const { return impl_->images[i]; }
VkImageView Swapchain::view(uint32_t i) const { return impl_->views[i]; }

}  // namespace vx::gpu
