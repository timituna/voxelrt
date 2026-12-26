#include "gpu/resources.h"

#include "gpu/barrier.h"
#include "gpu/vma.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>

namespace vx::gpu {

Buffer::Buffer(const Context& context, const BufferDesc& desc) : allocator_(context.allocator()), size_(desc.size) {
    VkBufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = desc.size;
    info.usage = desc.usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    if (desc.memory == Memory::Upload)
        allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    if (desc.memory == Memory::Readback)
        allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;

    VmaAllocationInfo result{};
    const VkResult status = vmaCreateBuffer(allocator_, &info, &allocation, &handle_, &allocation_, &result);
    check(status, std::format("create buffer '{}' ({} bytes)", desc.name, desc.size).c_str());
    mapped_ = static_cast<std::byte*>(result.pMappedData);
    vmaSetAllocationName(allocator_, allocation_, desc.name);
    context.setName(VK_OBJECT_TYPE_BUFFER, handle_, desc.name);
}

Buffer& Buffer::operator=(Buffer&& other) noexcept {
    std::swap(allocator_, other.allocator_);
    std::swap(allocation_, other.allocation_);
    std::swap(handle_, other.handle_);
    std::swap(size_, other.size_);
    std::swap(mapped_, other.mapped_);
    return *this;
}

Buffer::~Buffer() {
    if (handle_) vmaDestroyBuffer(allocator_, handle_, allocation_);
}

void Buffer::flush(VkDeviceSize offset, VkDeviceSize size) const {
    check(vmaFlushAllocation(allocator_, allocation_, offset, size), "flush buffer");
}

void Buffer::invalidate() const {
    check(vmaInvalidateAllocation(allocator_, allocation_, 0, VK_WHOLE_SIZE), "invalidate buffer");
}

Image::Image(Context& context, const ImageDesc& desc)
    : device_(context.device()), allocator_(context.allocator()), extent_(desc.extent), format_(desc.format) {
    VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = desc.type;
    info.format = desc.format;
    info.extent = desc.extent;
    info.mipLevels = desc.mipLevels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = desc.usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    allocation.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    const VkResult status = vmaCreateImage(allocator_, &info, &allocation, &handle_, &allocation_, nullptr);
    check(status, std::format("create image '{}' ({} x {} x {})", desc.name, desc.extent.width, desc.extent.height,
                              desc.extent.depth)
                      .c_str());
    vmaSetAllocationName(allocator_, allocation_, desc.name);
    context.setName(VK_OBJECT_TYPE_IMAGE, handle_, desc.name);

    VkImageViewCreateInfo viewInfo{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image = handle_;
    viewInfo.viewType = desc.type == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = desc.format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, desc.mipLevels, 0, 1};
    if (const VkResult viewStatus = vkCreateImageView(device_, &viewInfo, nullptr, &view_); viewStatus != VK_SUCCESS) {
        vmaDestroyImage(allocator_, handle_, allocation_);
        check(viewStatus, "create image view");
    }
    context.setName(VK_OBJECT_TYPE_IMAGE_VIEW, view_, std::string(desc.name) + " view");

    context.submitImmediate([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, handle_, {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE},
                     {VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT},
                     VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    });
}

Image& Image::operator=(Image&& other) noexcept {
    std::swap(device_, other.device_);
    std::swap(allocator_, other.allocator_);
    std::swap(allocation_, other.allocation_);
    std::swap(handle_, other.handle_);
    std::swap(view_, other.view_);
    std::swap(extent_, other.extent_);
    std::swap(format_, other.format_);
    return *this;
}

Image::~Image() {
    if (view_) vkDestroyImageView(device_, view_, nullptr);
    if (handle_) vmaDestroyImage(allocator_, handle_, allocation_);
}

Image makeTexture(Context& context, VkExtent2D extent, std::span<const std::byte> pixels, const char* name, VkFormat format) {
    const uint32_t levels = static_cast<uint32_t>(std::bit_width(std::max(extent.width, extent.height)));
    Image image(context, {.extent = {extent.width, extent.height, 1},
                          .format = format,
                          .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                          .mipLevels = levels,
                          .name = name});
    const Buffer staging(context, {.size = pixels.size(), .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT, .memory = Memory::Upload, .name = "texture upload"});
    std::memcpy(staging.mapped(), pixels.data(), pixels.size());
    staging.flush(0, VK_WHOLE_SIZE);
    context.submitImmediate([&](VkCommandBuffer cmd) {
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = image.extent();
        vkCmdCopyBufferToImage(cmd, staging.handle(), image.handle(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        const auto sizeOf = [&](uint32_t level) { return VkOffset3D{int32_t(std::max(extent.width >> level, 1u)), int32_t(std::max(extent.height >> level, 1u)), 1}; };
        constexpr Access kWritten{VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
        for (uint32_t level = 1; level < levels; ++level) { // each one from the one before
            imageBarrier(cmd, image.handle(), kWritten, {VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT});
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
            blit.srcOffsets[1] = sizeOf(level - 1);
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
            blit.dstOffsets[1] = sizeOf(level);
            vkCmdBlitImage(cmd, image.handle(), VK_IMAGE_LAYOUT_GENERAL, image.handle(), VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
        }
        imageBarrier(cmd, image.handle(), kWritten, {VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT});
    });
    return image;
}

std::vector<std::byte> readImage(Context& context, const Image& image, uint32_t bytesPerPixel) {
    const VkExtent3D extent = image.extent();
    const Buffer buffer(context, {.size = VkDeviceSize(extent.width) * extent.height * bytesPerPixel,
                                  .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                  .memory = Memory::Readback,
                                  .name = "readback"});
    context.submitImmediate([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, image.handle(), {VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT},
                     {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT});
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = extent;
        vkCmdCopyImageToBuffer(cmd, image.handle(), VK_IMAGE_LAYOUT_GENERAL, buffer.handle(), 1, &region);
        memoryBarrier(cmd, {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT},
                      {VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT});
    });
    buffer.invalidate();
    return {buffer.mapped(), buffer.mapped() + buffer.size()};
}

} // namespace vx::gpu
