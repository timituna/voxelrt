# vx_gpu: everything that owns raw Vulkan objects shared by the renderer and the display.
# vk-bootstrap and VMA are PRIVATE: they never appear in a header of this module (design 4.2).
add_library(vx_gpu STATIC
    barrier.cpp
    context.cpp
    device_choice.cpp
    frame_ring.cpp
    gpu_timer.cpp
    resources.cpp
    shader.cpp
    staging_ring.cpp
    swapchain.cpp
    vma_impl.cpp)
target_link_libraries(vx_gpu
    PUBLIC vx_core vx_vulkan
    PRIVATE vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator)
vx_set_warnings(vx_gpu)
