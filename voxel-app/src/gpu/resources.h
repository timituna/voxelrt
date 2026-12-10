#pragma once
#include <cstdint>
#include <utility>

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

// RAII wrappers for VMA-backed buffers and images. Move-only; destroy their
// Vulkan objects when they go out of scope.
namespace vx::gpu {

enum class MemoryKind {
    DeviceLocal,  // GPU only
    Upload,       // host-visible, persistently mapped, written sequentially by the CPU
    Readback,     // host-visible, persistently mapped, read by the CPU
};

class Buffer {
public:
    Buffer() = default;
    Buffer(VmaAllocator allocator, VkDeviceSize size, VkBufferUsageFlags usage, MemoryKind kind);
    ~Buffer() { reset(); }
    Buffer(Buffer&& o) noexcept { *this = std::move(o); }
    Buffer& operator=(Buffer&& o) noexcept;
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    VkBuffer handle() const { return buffer_; }
    VkDeviceSize size() const { return size_; }
    void* mapped() const { return mapped_; }  // nullptr for DeviceLocal
    explicit operator bool() const { return buffer_ != VK_NULL_HANDLE; }
    void reset();

private:
    VmaAllocator allocator_ = nullptr;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = nullptr;
    VkDeviceSize size_ = 0;
    void* mapped_ = nullptr;
};

class Image {
public:
    Image() = default;
    Image(VmaAllocator allocator, VkDevice device, VkExtent2D extent, VkFormat format,
          VkImageUsageFlags usage);
    ~Image() { reset(); }
    Image(Image&& o) noexcept { *this = std::move(o); }
    Image& operator=(Image&& o) noexcept;
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    VkImage handle() const { return image_; }
    VkImageView view() const { return view_; }
    VkFormat format() const { return format_; }
    VkExtent2D extent() const { return extent_; }
    explicit operator bool() const { return image_ != VK_NULL_HANDLE; }
    void reset();

private:
    VmaAllocator allocator_ = nullptr;
    VkDevice device_ = VK_NULL_HANDLE;
    VkImage image_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = nullptr;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkExtent2D extent_{0, 0};
};

// Throws std::runtime_error with `what` and the VkResult name on failure.
void check(VkResult result, const char* what);

}  // namespace vx::gpu
