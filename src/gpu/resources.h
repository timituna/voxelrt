// RAII buffers and images. Images live in VK_IMAGE_LAYOUT_GENERAL from creation (design 6.2).
#pragma once

#include "gpu/context.h"

#include <cstddef>
#include <span>
#include <vector>

struct VmaAllocation_T;

namespace vx::gpu {

enum class Memory {
    Device,   // GPU only
    Upload,   // CPU writes sequentially, GPU reads; persistently mapped
    Readback, // GPU writes, CPU reads; persistently mapped, call invalidate() before reading
};

struct BufferDesc {
    VkDeviceSize size = 0;
    VkBufferUsageFlags usage = 0;
    Memory memory = Memory::Device;
    const char* name = "buffer";
};

class Buffer {
public:
    Buffer() = default;
    Buffer(const Context& context, const BufferDesc& desc);
    Buffer(Buffer&& other) noexcept { *this = std::move(other); }
    Buffer& operator=(Buffer&& other) noexcept;
    ~Buffer();

    VkBuffer handle() const { return handle_; }
    VkDeviceSize size() const { return size_; }
    std::byte* mapped() const { return mapped_; }
    void flush(VkDeviceSize offset, VkDeviceSize size) const; // after CPU writes to Upload memory
    void invalidate() const;                                  // before CPU reads of Readback memory

private:
    VmaAllocator_T* allocator_ = nullptr;
    VmaAllocation_T* allocation_ = nullptr;
    VkBuffer handle_ = VK_NULL_HANDLE;
    VkDeviceSize size_ = 0;
    std::byte* mapped_ = nullptr;
};

struct ImageDesc {
    VkExtent3D extent{0, 0, 1};
    VkImageType type = VK_IMAGE_TYPE_2D;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageUsageFlags usage = 0;
    uint32_t mipLevels = 1;
    const char* name = "image";
};

class Image {
public:
    Image() = default;
    Image(Context& context, const ImageDesc& desc); // submits the transition to GENERAL and waits
    Image(Image&& other) noexcept { *this = std::move(other); }
    Image& operator=(Image&& other) noexcept;
    ~Image();

    VkImage handle() const { return handle_; }
    VkImageView view() const { return view_; }
    VkExtent3D extent() const { return extent_; }
    VkFormat format() const { return format_; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator_T* allocator_ = nullptr;
    VmaAllocation_T* allocation_ = nullptr;
    VkImage handle_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE;
    VkExtent3D extent_{0, 0, 0};
    VkFormat format_ = VK_FORMAT_UNDEFINED;
};

// An image for shaders to sample, with all of its smaller versions. Waits for the GPU.
Image makeTexture(Context& context, VkExtent2D extent, std::span<const std::byte> pixels, const char* name, VkFormat format = VK_FORMAT_R8G8B8A8_SRGB);

// Copies a whole 2D image to the CPU, tightly packed. Waits for the GPU.
std::vector<std::byte> readImage(Context& context, const Image& image, uint32_t bytesPerPixel);

} // namespace vx::gpu
