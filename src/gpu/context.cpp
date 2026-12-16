#include <cstdio>
#include <cstring>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#pragma GCC diagnostic pop

#include <VkBootstrap.h>
#include "gpu/context.h"
#include <fstream>
#include <iostream>

namespace vx::gpu {

struct Context::Impl {
    vkb::Instance vkbInstance;
};

Context::~Context() { shutdown(); }

bool Context::initInstance(const ContextCreateInfo& info) {
    vkb::InstanceBuilder builder;
    builder.set_app_name("voxel-app")
           .require_api_version(1, 3, 0);

    if (info.enableValidation) {
        builder.request_validation_layers()
               .use_default_debug_messenger();
    }
    for (const char* ext : info.requiredInstanceExtensions) {
        builder.enable_extension(ext);
    }

    auto instRet = builder.build();
    if (!instRet) {
        std::cerr << "[vx_gpu] Instance creation failed: " << instRet.error().message() << "\n";
        return false;
    }
    impl_           = new Impl{instRet.value()};
    instance_       = impl_->vkbInstance.instance;
    debugMessenger_ = impl_->vkbInstance.debug_messenger;
    return true;
}

bool Context::initDevice(VkSurfaceKHR surface, const ContextCreateInfo& info) {
    (void)info;
    VkPhysicalDeviceVulkan13Features f13{};
    f13.sType            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;

    VkPhysicalDeviceVulkan12Features f12{};
    f12.sType             = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    f12.scalarBlockLayout = VK_TRUE;

    vkb::PhysicalDeviceSelector selector{impl_->vkbInstance};
    selector.set_minimum_version(1, 3)
            .set_required_features_13(f13)
            .set_required_features_12(f12);

    if (surface != VK_NULL_HANDLE) {
        selector.set_surface(surface)
                .add_required_extension(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    } else {
        selector.defer_surface_initialization();
    }

    auto physRet = selector.select();
    if (!physRet) {
        std::cerr << "[vx_gpu] No suitable Vulkan 1.3 device found: " << physRet.error().message() << "\n";
        return false;
    }
    physicalDevice_ = physRet->physical_device;
    std::cout << "[vx_gpu] Selected GPU: " << physRet->name << "\n";

    vkb::DeviceBuilder devBuilder{*physRet};
    auto devRet = devBuilder.build();
    if (!devRet) {
        std::cerr << "[vx_gpu] Logical device creation failed: " << devRet.error().message() << "\n";
        return false;
    }
    device_      = devRet->device;
    queue_       = devRet->get_queue(vkb::QueueType::graphics).value();
    queueFamily_ = devRet->get_queue_index(vkb::QueueType::graphics).value();

    VmaAllocatorCreateInfo allocInfo{};
    allocInfo.physicalDevice   = physicalDevice_;
    allocInfo.device           = device_;
    allocInfo.instance         = instance_;
    allocInfo.vulkanApiVersion = VK_API_VERSION_1_3;
    if (vmaCreateAllocator(&allocInfo, &allocator_) != VK_SUCCESS) {
        std::cerr << "[vx_gpu] vmaCreateAllocator failed\n";
        return false;
    }

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily_;
    vkCreateCommandPool(device_, &poolInfo, nullptr, &immPool_);

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    vkCreateFence(device_, &fenceInfo, nullptr, &immFence_);
    return true;
}

void Context::shutdown() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        if (immFence_)  vkDestroyFence(device_, immFence_, nullptr);
        if (immPool_)   vkDestroyCommandPool(device_, immPool_, nullptr);
        if (allocator_) vmaDestroyAllocator(allocator_);
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    if (impl_) {
        vkb::destroy_instance(impl_->vkbInstance);
        delete impl_;
        impl_           = nullptr;
        instance_       = VK_NULL_HANDLE;
        debugMessenger_ = VK_NULL_HANDLE;
    }
}

Buffer Context::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible) {
    VkBufferCreateInfo bufInfo{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufInfo.size  = size;
    bufInfo.usage = usage;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    if (hostVisible) {
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                          VMA_ALLOCATION_CREATE_MAPPED_BIT;
    }

    Buffer out;
    out.size = size;
    VmaAllocationInfo resInfo{};
    vmaCreateBuffer(allocator_, &bufInfo, &allocInfo, &out.handle, &out.allocation, &resInfo);
    out.mapped = resInfo.pMappedData;
    return out;
}

void Context::destroyBuffer(Buffer& buf) {
    if (buf.handle != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, buf.handle, buf.allocation);
        buf = {};
    }
}

Image Context::createImage2D(uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage) {
    VkImageCreateInfo imgInfo{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imgInfo.imageType   = VK_IMAGE_TYPE_2D;
    imgInfo.format      = fmt;
    imgInfo.extent      = {w, h, 1};
    imgInfo.mipLevels   = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.samples     = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling      = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage       = usage;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    Image out;
    out.format = fmt;
    out.extent = {w, h, 1};
    vmaCreateImage(allocator_, &imgInfo, &allocInfo, &out.handle, &out.allocation, nullptr);

    VkImageViewCreateInfo viewInfo{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image            = out.handle;
    viewInfo.viewType         = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format           = fmt;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCreateImageView(device_, &viewInfo, nullptr, &out.view);
    return out;
}

Image Context::createImage3D(uint32_t w, uint32_t h, uint32_t d, VkFormat fmt, VkImageUsageFlags usage) {
    VkImageCreateInfo imgInfo{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imgInfo.imageType   = VK_IMAGE_TYPE_3D;
    imgInfo.format      = fmt;
    imgInfo.extent      = {w, h, d};
    imgInfo.mipLevels   = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.samples     = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling      = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage       = usage;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    Image out;
    out.format = fmt;
    out.extent = {w, h, d};
    vmaCreateImage(allocator_, &imgInfo, &allocInfo, &out.handle, &out.allocation, nullptr);

    VkImageViewCreateInfo viewInfo{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image            = out.handle;
    viewInfo.viewType         = VK_IMAGE_VIEW_TYPE_3D;
    viewInfo.format           = fmt;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCreateImageView(device_, &viewInfo, nullptr, &out.view);
    return out;
}

void Context::destroyImage(Image& img) {
    if (img.view != VK_NULL_HANDLE)   vkDestroyImageView(device_, img.view, nullptr);
    if (img.handle != VK_NULL_HANDLE) vmaDestroyImage(allocator_, img.handle, img.allocation);
    img = {};
}

VkShaderModule Context::loadShaderModule(const std::filesystem::path& spvPath) {
    std::ifstream file(spvPath, std::ios::binary | std::ios::ate);
    if (!file) return VK_NULL_HANDLE;
    size_t size = static_cast<size_t>(file.tellg());
    std::vector<uint32_t> code(size / sizeof(uint32_t));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(code.data()), size);

    VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = code.size() * sizeof(uint32_t);
    info.pCode    = code.data();
    VkShaderModule mod = VK_NULL_HANDLE;
    vkCreateShaderModule(device_, &info, nullptr, &mod);
    return mod;
}

void Context::immediateSubmit(std::function<void(VkCommandBuffer)>&& recordFn) {
    vkResetCommandPool(device_, immPool_, 0);
    VkCommandBufferAllocateInfo allocInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocInfo.commandPool        = immPool_;
    allocInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(device_, &allocInfo, &cmd);

    VkCommandBufferBeginInfo beginInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &beginInfo);
    recordFn(cmd);
    vkEndCommandBuffer(cmd);

    VkCommandBufferSubmitInfo cmdInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cmdInfo.commandBuffer = cmd;
    VkSubmitInfo2 submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos    = &cmdInfo;

    vkQueueSubmit2(queue_, 1, &submit, immFence_);
    vkWaitForFences(device_, 1, &immFence_, VK_TRUE, UINT64_MAX);
    vkResetFences(device_, 1, &immFence_);
}

} // namespace vx::gpu